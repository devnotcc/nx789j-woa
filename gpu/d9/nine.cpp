// SPDX-License-Identifier: AGPL-3.0-or-later (part of nxd3d)
// Direct3D 9 for every program: Windows' own d3d9.dll calls this display driver, DXVK's Direct3D 9 engine does the work.
// Windows' runtime has already checked every call and keeps the copies of "managed" textures and buffers itself.
#include "thirdparty/dxvk/src/d3d9/d3d9_device.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_interface.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_annotation.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_query.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_util.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_texture.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_buffer.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_initializer.h"
#include "thirdparty/dxvk/src/d3d9/d3d9_format_helpers.h"
#include "thirdparty/dxvk/src/dxvk/dxvk_swapchain_blitter.h"
#include "thirdparty/dxvk/src/util/sync/sync_signal.h"
#include "thirdparty/dxvk/src/wsi/wsi_edid.h"
#undef ERROR
#include <winddk_compat.h>
#include <d3dumddi.h>
#include "nine.h"
extern "C" {
#include "nxvk.h"
#include "nxtag.h"
}
#define INFO(...) virtio_wddm_log(__FILE__, __LINE__, "INFO", __VA_ARGS__)
#define ERR(...) virtio_wddm_log(__FILE__, __LINE__, "ERROR", __VA_ARGS__)
#define FEW(n, ...) do { static int few; if (few < (n)) { few++; INFO(__VA_ARGS__); } } while (0)

namespace dxvk::wsi { std::optional<WsiDisplayMetadata> parseColorimetryInfo(const WsiEdidData &) { return std::nullopt; } }
namespace dxvk {
D3D9GlobalAnnotationList D3D9GlobalAnnotationList::s_instance;

struct Adapter {
    HANDLE rt = nullptr;
    NXVK vk = { };
    VkInstance inst = VK_NULL_HANDLE;
    Com<D3D9InterfaceEx> api;
    std::vector<FORMATOP> formats;
};

struct Sys { uint8_t *p; UINT pitch, slice, w, h, d; };
struct Res {
    HANDLE rt = nullptr;
    D3DDDI_RESOURCEFLAGS f = { };
    D3D9Format fmt = D3D9Format::Unknown;
    UINT mips = 1, w = 0, h = 0;                    // mips as DXVK counts them
    bool opened = false;
    std::vector<Sys> sys;                           // memory of the program or of Windows
    Com<IDirect3DBaseTexture9> tex;                 // one of these four otherwise
    std::vector<Com<D3D9Surface>> plain;
    Com<D3D9VertexBuffer> vb;
    Com<D3D9IndexBuffer> ib;
    std::vector<NX9_PIC> pic;                       // memory Windows knows as well
    std::vector<Rc<DxvkImage>> scan;                // upright pictures for the panel when the program's own have another size or direction
    Rc<DxvkSwapchainBlitter> blit;
    UINT turn = 0;
    bool away = false; int resident = 0;            // a single picture handed to Windows, not asked back yet
    HANDLE ticket = nullptr;                        // set when Windows' queue has copied it
    HANDLE winTicket[3] = { };
    Com<IDirect3DSurface9> out;                     // the shared picture itself; tex or plain[0] is then a private one the program draws on
    ~Res() { if (ticket) CloseHandle(ticket); for (HANDLE t : winTicket) if (t) CloseHandle(t); }
    std::vector<NX9_PIC> win; std::vector<Com<D3D9Surface>> winSurf; UINT winAt = 0;      // copies for a window: only these are known to the kernel

    D3D9CommonBuffer *buf() { return vb != nullptr ? vb->GetCommonBuffer() : ib != nullptr ? ib->GetCommonBuffer() : nullptr; }
    // DXVK's picture and the number of the part inside it
    D3D9CommonTexture *common(UINT &sub)
    {
        if (tex != nullptr) return GetCommonTexture(tex.ptr());
        if (sub >= plain.size()) return nullptr;
        UINT i = sub; sub = 0;
        return plain[i]->GetCommonTexture();
    }
    Com<IDirect3DSurface9> surf(UINT sub)
    {
        Com<IDirect3DSurface9> s;
        if (tex != nullptr) {
            if (f.CubeMap) static_cast<D3D9TextureCube *>(tex.ptr())->GetCubeMapSurface(D3DCUBEMAP_FACES(sub / mips), sub % mips, &s);
            else if (!f.Volume) static_cast<D3D9Texture2D *>(tex.ptr())->GetSurfaceLevel(sub, &s);
        } else if (sub < plain.size()) s = plain[sub].ptr();
        return s;
    }
};

struct NxNine;
static Com<D3D9Surface> makeOwn(NxNine *d, D3D9_COMMON_TEXTURE_DESC *c);
static Com<IDirect3DBaseTexture9> makeOwnTex(NxNine *d, D3D9CommonTexture *like);

struct NxNine {
    Adapter *ad;
    HANDLE rt;
    D3DDDI_DEVICECALLBACKS cb;                      // copied: Windows' own table is gone after CreateDevice
    void *k = nullptr;                              // kernel side, see nine.h
    Com<D3D9DeviceEx> dev;
    Rc<sync::CallbackFence> done = new sync::CallbackFence();
    uint64_t doneAt = 0;
    const uint8_t *umV = nullptr, *umI = nullptr;   // vertices and indices straight from the program's memory
    UINT umStride = 0, umIndex = 0, ibStride = 2;
    IDirect3DVertexBuffer9 *vb0 = nullptr; UINT vb0off = 0, vb0stride = 0;

    void init()
    {
        D3DPRESENT_PARAMETERS pp = { };
        dev->NxDdi = true;
        dev->ResetState(&pp);
        dev->ExecuteFlush(false);
        dev->SynchronizeCsThread(DxvkCsThread::SynchronizeAll);
    }
    D3D9Initializer *fresh() { return &*dev->m_initializer; }
    void idle() { dev->ExecuteFlush(false); dev->SynchronizeCsThread(DxvkCsThread::SynchronizeAll); }
    void waitOff(uint64_t name, unsigned *fit)
    {
        HANDLE ev = nx9_off(k, name, fit);
        if (ev) dev->EmitCs([ev] (DxvkContext *) { WaitForSingleObject(ev, 60); CloseHandle(ev); });
    }
    Res *rt0 = nullptr;                             // bound as the first target
    // The GPU work that follows waits for this ticket
    void hold(HANDLE &ev) { if (ev) dev->EmitCs([ev] (DxvkContext *) { nx9_tell_wait(ev); }); ev = nullptr; }
    // Before a picture is drawn on again that Windows was given
    void back(Res *r, bool binds = false)
    {
        if (r) hold(r->ticket);
        if (!r || !r->away) return;
        r->away = false;
        // From the second picture on the program draws on a private picture, copied into the shared one at the end. The GPU runs all jobs one
        // after the other, so the compositor finds the shared one before or after that copy, never half drawn. Waiting until it lets go of
        // it instead (nx9_tell) cost up to half the pictures per second.
        if (r->out == nullptr && r->mips == 1 && !r->f.CubeMap && !r->f.Volume && (r->tex != nullptr || r->plain.size() == 1) && (binds || r != rt0)) {
            Com<IDirect3DSurface9> old = r->surf(0);
            try {
                if (r->tex != nullptr) r->tex = makeOwnTex(this, GetCommonTexture(r->tex.ptr()));
                else { D3D9_COMMON_TEXTURE_DESC c = *r->plain[0]->GetCommonTexture()->Desc(); r->plain[0] = makeOwn(this, &c); }
                r->out = old;
                dev->StretchRect(old.ptr(), nullptr, r->surf(0).ptr(), nullptr, D3DTEXF_NONE);
                FEW(4, "9: %ux%u: drawn privately from now on", r->w, r->h);
            } catch (const DxvkError &e) { ERR("9: no private picture: %s", e.message().c_str()); }
        }
        if (r->out != nullptr) return;
        r->ticket = nx9_tell(k, r->pic[0].alloc, &r->resident);
        hold(r->ticket);
    }
    // Hands everything over; Windows' queue goes on with the present when the GPU has finished it
    HRESULT finish()
    {
        uint64_t v = ++doneAt;
        HANDLE ev = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        if (!ev) return HRESULT_FROM_WIN32(GetLastError());
        done->setCallback(v, [ev] { SetEvent(ev); });
        dev->EmitCs([f = done, v] (DxvkContext *ctx) { ctx->signal(f, v); });
        dev->ExecuteFlush(false);
        if (nx9_wait_in_kernel(k, ev)) return S_OK;
        DWORD w = WaitForSingleObject(ev, 10000);
        if (w != WAIT_OBJECT_0) { ERR("9: the GPU does not finish"); return E_FAIL; }
        CloseHandle(ev);
        return S_OK;
    }
    static Rc<DxvkImageView> view(const Rc<DxvkImage> &im, VkImageUsageFlagBits use)
    {
        DxvkImageViewKey v;
        v.viewType = VK_IMAGE_VIEW_TYPE_2D; v.usage = use; v.format = im->info().format; v.aspects = VK_IMAGE_ASPECT_COLOR_BIT;
        v.mipCount = 1; v.layerCount = 1;
        return im->createView(v);
    }
    void toPanel(Res *r, UINT sub, unsigned fit)
    {
        Rc<DxvkImage> src = r->plain[sub]->GetCommonTexture()->GetImage(), dst = r->scan[sub];
        bool side = r->turn == 1 || r->turn == 3;
        unsigned W = dst->info().extent.width, H = dst->info().extent.height, w = side ? r->h : r->w, h = side ? r->w : r->h, dw = W, dh = H;
        if (fit == NX_FIT_CENTER && w <= W && h <= H) { dw = w; dh = h; }
        else if (fit != NX_FIT_STRETCH) {
            if (uint64_t(W) * h > uint64_t(H) * w) dw = unsigned((uint64_t(w) * H + h / 2) / h); else dh = unsigned((uint64_t(h) * W + w / 2) / w);
            if (W - dw < 8) dw = W;                 // modes of the panel's shape are rounded: no hair-thin edges
            if (H - dh < 16) dh = H;
        }
        VkRect2D d = { { int32_t((W - dw) / 2), int32_t((H - dh) / 2) }, { dw, dh } }, s = { { 0, 0 }, { r->w, r->h } };
        dev->EmitCs([b = r->blit, dv = view(dst, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT), sv = view(src, VK_IMAGE_USAGE_SAMPLED_BIT), d, s] (DxvkContext *ctx) {
            auto o = ctx->beginExternalRendering();
            b->present(o, dv, d, sv, s);
        });
    }
    // Part of a vertex or index buffer from ordinary memory
    HRESULT fill(D3D9CommonBuffer *b, UINT to, const uint8_t *src, UINT n)
    {
        if (!b->NxLazy()) {                         // the program writes to it too
            void *p = nullptr;
            HRESULT hr = dev->LockBuffer(b, to, n, &p, 0);
            if (FAILED(hr)) return hr;
            memcpy(p, src, n);
            return dev->UnlockBuffer(b);
        }
        if (to >= b->Desc()->Size) return S_OK;
        n = std::min(n, b->Desc()->Size - to);
        if (!n) return S_OK;
        dev->ThrottleAllocation();
        D3D9BufferSlice m = dev->AllocStagingBuffer(n);
        memcpy(m.mapPtr, src, n);
        dev->EmitCs([t = b->GetBufferSlice<D3D9_COMMON_BUFFER_TYPE_REAL>(to, n), m = std::move(m.slice)] (DxvkContext *ctx) {
            ctx->copyBuffer(t.buffer(), t.offset(), m.buffer(), m.offset(), t.length());
        });
        dev->ConsiderFlush(GpuFlushType::ImplicitWeakHint);
        return S_OK;
    }
    // One part of a picture from ordinary memory
    void upload(D3D9CommonTexture *t, UINT sub, const uint8_t *src, UINT pitch, UINT slice, VkOffset3D o, VkExtent3D e)
    {
        Rc<DxvkImage> im = t->GetImage();
        if (im == nullptr || !src) return;
        dev->ThrottleAllocation();
        auto conv = t->GetFormatMapping().ConversionFormatInfo;
        auto fi = lookupFormatInfo(t->GetFormatMapping().Format);
        auto ds = t->GetSubresourceFromIndex(fi->aspectMask, sub);
        VkExtent3D level = t->GetExtentMip(ds.mipLevel);
        if (conv.FormatType == D3D9ConversionFormat_None) {
            VkOffset3D a = { int32_t(alignDown(o.x, fi->blockSize.width)), int32_t(alignDown(o.y, fi->blockSize.height)), int32_t(alignDown(o.z, fi->blockSize.depth)) };
            e.width += o.x - a.x; e.height += o.y - a.y; e.depth += o.z - a.z;
            VkExtent3D n = util::computeBlockCount(e, fi->blockSize);
            VkExtent3D ae = util::snapExtent3D(a, util::computeBlockExtent(n, fi->blockSize), level);
            if (!ae.width || !ae.height || !ae.depth) return;
            D3D9BufferSlice b = dev->AllocStagingBuffer(VkDeviceSize(n.width) * n.height * n.depth * fi->elementSize);
            util::packImageData(b.mapPtr, src, n, fi->elementSize, pitch, slice ? slice : pitch * n.height);
            VkFormat ds32 = GetPackedDepthStencilFormat(t->Desc()->Format);
            VkImageSubresourceLayers l = { ds.aspectMask, ds.mipLevel, ds.arrayLayer, 1 };
            dev->EmitCs([b = std::move(b.slice), im = std::move(im), l, a, ae, ds32] (DxvkContext *ctx) {
                ctx->copyBufferToImage(im, l, a, ae, b.buffer(), b.offset(), 0, 0, ds32);
            });
        } else {
            if (o.x || o.y || o.z || e != level) { FEW(5, "9: part of a converted picture: whole one needed"); return; }
            UINT es = fi->elementSize; VkExtent3D bs = fi->blockSize;
            if (fi->flags.test(DxvkFormatFlag::MultiPlane)) { es = fi->planes[0].elementSize; bs = { fi->planes[0].blockSize.width, fi->planes[0].blockSize.height, 1u }; }
            VkExtent3D n = util::computeBlockCount(level, bs);
            UINT planes = std::min(t->GetPlaneCount(), 2u);
            n.height *= planes;
            VkDeviceSize pp = align(n.width * es, 4);
            D3D9BufferSlice b = dev->AllocStagingBuffer(std::max<VkDeviceSize>(t->GetMipSize(sub), pp * n.height));
            for (UINT y = 0; y < n.height; y++) memcpy(static_cast<uint8_t *>(b.mapPtr) + y * pp, src + y * pitch, n.width * es);
            VkImageSubresourceLayers l = { lookupFormatInfo(conv.Format)->aspectMask, ds.mipLevel, ds.arrayLayer, 1 };
            dev->EmitCs([c = dev->m_converter, conv, im = std::move(im), l, b = std::move(b.slice)] (DxvkContext *ctx) {
                auto x = ctx->beginExternalRendering();
                c->ConvertFormat(x, conv, im, l, b);
            });
        }
        t->SetNeedsReadback(sub, true);
        if (t->IsAutomaticMip()) dev->MarkTextureMipsDirty(t);
        dev->ConsiderFlush(GpuFlushType::ImplicitWeakHint);
    }
    // where a box starts in memory
    static const uint8_t *at(const Sys &s, const DxvkFormatInfo *fi, UINT x, UINT y, UINT z)
    {
        return s.p + size_t(z) * s.slice + size_t(y / fi->blockSize.height) * s.pitch + size_t(x / fi->blockSize.width) * fi->elementSize;
    }
    const DxvkFormatInfo *info(D3D9Format f)
    {
        auto m = dev->LookupFormat(f);
        return m.IsValid() ? lookupFormatInfo(m.Format) : dev->UnsupportedFormatInfo(f);
    }
    HRESULT readBack(Res *s, UINT sub, const RECT &r, Res *d, UINT dsub, const RECT &dr)
    {
        UINT ss = sub; D3D9CommonTexture *t = s->common(ss);
        if (!t || dsub >= d->sys.size()) return E_INVALIDARG;
        auto fi = info(s->fmt);
        D3DLOCKED_BOX b;
        HRESULT hr = dev->LockImage(t, ss / s->mips, ss % s->mips, &b, nullptr, D3DLOCK_READONLY);
        if (FAILED(hr)) { FEW(5, "9: reading a picture back: 0x%08lx", hr); return hr; }
        UINT rows = (r.bottom - r.top + fi->blockSize.height - 1) / fi->blockSize.height, bytes = (r.right - r.left + fi->blockSize.width - 1) / fi->blockSize.width * fi->elementSize;
        const uint8_t *from = static_cast<const uint8_t *>(b.pBits) + (r.top / fi->blockSize.height) * b.RowPitch + (r.left / fi->blockSize.width) * fi->elementSize;
        uint8_t *to = const_cast<uint8_t *>(at(d->sys[dsub], fi, dr.left, dr.top, 0));
        for (UINT y = 0; y < rows; y++) memcpy(to + size_t(y) * d->sys[dsub].pitch, from + size_t(y) * b.RowPitch, bytes);
        dev->UnlockImage(t, ss / s->mips, ss % s->mips);
        return S_OK;
    }
};
}
using namespace dxvk;

static NxNine *D(HANDLE h) { return static_cast<NxNine *>(h); }
static Res *R(HANDLE h) { return static_cast<Res *>(h); }
#define FN(name, ...) static HRESULT APIENTRY name(HANDLE h, __VA_ARGS__)

// ---- everything not written: says so once and lets the program go on
static const char *stubName[256];
template<int N, class... A> static HRESULT APIENTRY Stub(A...) { static bool told; if (!told) { told = true; INFO("9: %s is not there yet", stubName[N]); } return S_OK; }
template<int N, class... A> static void stub(HRESULT (APIENTRY *&p)(A...), const char *n) { stubName[N] = n; p = &Stub<N, A...>; }

// ---- pictures and buffers
static UINT sameDepth(UINT f) { return f == 72 || f == 74 || f == 76 || f == 78 ? f + 1 : f; }      // Windows has two names for each depth format
static bool dxgiOf(D3D9Format f, unsigned &x)
{
    switch (f) {
    case D3D9Format::A8R8G8B8: x = 87; return true;
    case D3D9Format::X8R8G8B8: x = 88; return true;
    case D3D9Format::A8B8G8R8: case D3D9Format::X8B8G8R8: x = 28; return true;
    case D3D9Format::A2B10G10R10: x = 24; return true;
    case D3D9Format::A16B16G16R16F: x = 10; return true;
    default: return false;
    }
}
FN(DestroyResource, HANDLE hr)
{
    NxNine *d = D(h); Res *r = R(hr);
    bool kernel = !r->pic.empty() || !r->win.empty();
    if (r->vb != nullptr && d->vb0 == r->vb.ptr()) d->vb0 = nullptr;
    r->tex = nullptr; r->plain.clear(); r->vb = nullptr; r->ib = nullptr; r->scan.clear(); r->blit = nullptr; r->winSurf.clear();
    if (kernel) {
        d->idle();                                  // the kernel keeps the memory until the GPU is through with it
        for (auto &p : r->pic) nx9_drop(d->k, &p);
        for (auto &p : r->win) {
            nx9_drop(d->k, &p);
            D3DDDICB_DEALLOCATE a = { }; a.NumAllocations = 1; a.HandleList = &p.alloc;
            HRESULT e = d->cb.pfnDeallocateCb(d->rt, &a);
            if (FAILED(e)) ERR("9: giving a window copy back: 0x%08lx", e);
        }
        if (!r->opened && !r->pic.empty()) {
            D3DDDICB_DEALLOCATE a = { }; a.hResource = r->rt;
            HRESULT e = d->cb.pfnDeallocateCb(d->rt, &a);
            if (FAILED(e)) ERR("9: giving a picture back: 0x%08lx", e);
        }
    }
    delete r;
    return S_OK;
}
static Com<D3D9Surface> makeSurface(NxNine *d, D3D9_COMMON_TEXTURE_DESC *c, uint64_t given)
{
    d->dev->NxGiven = (VkImage)given;
    Com<D3D9Surface> s;
    try { s = new D3D9Surface(d->dev.ptr(), c, false, nullptr, nullptr); } catch (...) { d->dev->NxGiven = VK_NULL_HANDLE; throw; }
    d->dev->NxGiven = VK_NULL_HANDLE;
    d->dev->IncrementLosableCounter();
    if (!given) d->fresh()->InitTexture(s->GetCommonTexture());
    s->GetCommonTexture()->ClearDirtyBoxes();
    return s;
}
namespace dxvk { static Com<D3D9Surface> makeOwn(NxNine *d, D3D9_COMMON_TEXTURE_DESC *c) { return ::makeSurface(d, c, 0); }
static Com<IDirect3DBaseTexture9> makeOwnTex(NxNine *d, D3D9CommonTexture *like)
{
    D3D9_COMMON_TEXTURE_DESC c = *like->Desc();
    Com<IDirect3DBaseTexture9> t = new D3D9Texture2D(d->dev.ptr(), &c, false, nullptr);
    d->dev->IncrementLosableCounter();
    d->fresh()->InitTexture(GetCommonTexture(t.ptr()));
    GetCommonTexture(t.ptr())->ClearDirtyBoxes();
    return t;
} }
static HRESULT primary(NxNine *d, Res *r, const D3DDDIARG_CREATERESOURCE *a, D3D9_COMMON_TEXTURE_DESC *c)
{
    UINT turn = a->Rotation == D3DDDI_ROTATION_90 ? 3 : a->Rotation == D3DDDI_ROTATION_180 ? 2 : a->Rotation == D3DDDI_ROTATION_270 ? 1 : 0;
    bool side = turn == 1 || turn == 3;
    UINT up_w = side ? r->h : r->w, up_h = side ? r->w : r->h;
    bool small = up_w <= NX_SLOT_W && up_h <= NX_SLOT_H && (up_w != NX_SLOT_W || up_h != NX_SLOT_H);
    unsigned x = 88; bool known = dxgiOf(r->fmt, x);
    bool own = turn || small || c->MultiSample > D3DMULTISAMPLE_NONMASKABLE || !known;
    INFO("9: %u screen pictures %ux%u format %u direction %u samples %u hz %u/%u", a->SurfCount, r->w, r->h, UINT(r->fmt), a->Rotation, c->MultiSample, a->RefreshRate.Numerator, a->RefreshRate.Denominator);
    NX9_DESC n = { };
    n.w = small ? NX_SLOT_W : up_w; n.h = small ? NX_SLOT_H : up_h; n.dxgi = own && x != 87 ? 88 : x; n.bind = 0x28; n.mips = n.layers = 1; n.linear = 1; n.primary = 1;
    n.source = a->VidPnSourceId; n.turn = a->Rotation; n.hz_num = a->RefreshRate.Numerator; n.hz_den = a->RefreshRate.Denominator;
    if (small) { n.mode_w = up_w; n.mode_h = up_h; }
    std::vector<NX9_PIC> pic(a->SurfCount);
    HRESULT hr = nx9_make(d->k, r->rt, &n, a->SurfCount, pic.data(), nullptr);
    if (FAILED(hr)) return hr;
    r->pic = pic; r->turn = turn;
    c->IsBackBuffer = true; c->IsAttachmentOnly = false; c->Usage |= D3DUSAGE_RENDERTARGET;
    for (auto &p : r->pic) {
        if (own) {
            D3D9_COMMON_TEXTURE_DESC s = *c;
            s.Width = n.w; s.Height = n.h; s.Format = D3D9Format::X8R8G8B8; s.MultiSample = D3DMULTISAMPLE_NONE; s.MultisampleQuality = 0;
            Com<D3D9Surface> t = makeSurface(d, &s, p.image);
            r->scan.push_back(t->GetCommonTexture()->GetImage());
        }
        r->plain.push_back(makeSurface(d, c, own ? 0 : p.image));
    }
    if (own) { r->blit = new DxvkSwapchainBlitter(d->dev->GetDXVKDevice(), nullptr); r->blit->nxTurn = turn; }
    return S_OK;
}
static HRESULT makeResource(NxNine *d, Res *r, const D3DDDIARG_CREATERESOURCE *a)
{
    const D3DDDI_SURFACEINFO &s0 = a->pSurfList[0];
    r->rt = a->hResource; r->f = a->Flags; r->fmt = D3D9Format(sameDepth(a->Format)); r->w = s0.Width; r->h = std::max(1u, s0.Height); r->mips = std::max(1u, a->MipLevels);
    D3D9DeviceEx *dev = d->dev.ptr();
    if (a->Pool == D3DDDIPOOL_SYSTEMMEM) {
        for (UINT i = 0; i < a->SurfCount; i++) {
            const D3DDDI_SURFACEINFO &s = a->pSurfList[i];
            r->sys.push_back({ (uint8_t *)s.pSysMem, s.SysMemPitch, s.SysMemSlicePitch, s.Width, std::max(1u, s.Height), std::max(1u, s.Depth) });
        }
        return S_OK;
    }
    DWORD use = (r->f.RenderTarget ? D3DUSAGE_RENDERTARGET : 0) | (r->f.ZBuffer ? D3DUSAGE_DEPTHSTENCIL : 0) | (r->f.Dynamic ? D3DUSAGE_DYNAMIC : 0);
    if (r->f.VertexBuffer || r->f.IndexBuffer) {
        D3D9_BUFFER_DESC b = { };
        b.Type = r->f.VertexBuffer ? D3DRTYPE_VERTEXBUFFER : D3DRTYPE_INDEXBUFFER; b.Size = s0.Width; b.Pool = D3DPOOL_DEFAULT; b.FVF = a->Fvf;
        b.Usage = use | (r->f.WriteOnly ? D3DUSAGE_WRITEONLY : 0); b.Format = r->f.VertexBuffer ? D3D9Format::VERTEXDATA : r->fmt;
        if (r->f.VertexBuffer) { r->vb = new D3D9VertexBuffer(dev, &b, false); dev->IncrementLosableCounter(); d->fresh()->InitBuffer(r->vb->GetCommonBuffer()); }
        else { r->ib = new D3D9IndexBuffer(dev, &b, false); dev->IncrementLosableCounter(); d->fresh()->InitBuffer(r->ib->GetCommonBuffer()); }
        return S_OK;
    }
    if (r->f.DecodeRenderTarget || r->f.DecodeCompressedBuffer || r->f.VideoProcessRenderTarget) FEW(3, "9: a video picture is asked for, flags %x", r->f.Value);
    D3D9_COMMON_TEXTURE_DESC c = { };
    c.Width = r->w; c.Height = r->h; c.Depth = r->f.Volume ? std::max(1u, s0.Depth) : 1; c.ArraySize = r->f.CubeMap ? 6 : 1; c.MipLevels = r->mips; c.Usage = use; c.Format = r->fmt;
    c.Pool = D3DPOOL_DEFAULT; c.MultiSample = D3DMULTISAMPLE_TYPE(a->MultisampleType); c.MultisampleQuality = a->MultisampleQuality; c.IsLockable = true;
    bool texture = r->f.Texture || r->f.CubeMap || r->f.Volume;
    c.IsAttachmentOnly = !texture && (use & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL));
    if (r->f.Primary) return primary(d, r, a, &c);
    unsigned x;
    if (r->f.SharedResource && !r->f.Volume && !r->f.CubeMap && a->SurfCount == r->mips && c.MultiSample == D3DMULTISAMPLE_NONE && dxgiOf(r->fmt, x)) {
        NX9_DESC n = { }; NX9_PIC p;
        n.w = r->w; n.h = r->h; n.dxgi = x; n.bind = 0x28; n.misc = 2; n.mips = r->mips; n.layers = 1;
        HRESULT hr = nx9_make(d->k, r->rt, &n, 1, &p, nullptr);
        if (FAILED(hr)) return hr;
        r->pic.push_back(p);
        c.IsAttachmentOnly = false; c.Usage |= D3DUSAGE_RENDERTARGET;
    } else if (r->f.SharedResource) FEW(5, "9: shared picture %ux%u format %u flags %x: private one instead", r->w, r->h, UINT(r->fmt), r->f.Value);
    if (!texture) {
        c.MipLevels = r->mips = 1;
        for (UINT i = 0; i < a->SurfCount; i++) {
            c.Width = a->pSurfList[i].Width; c.Height = std::max(1u, a->pSurfList[i].Height);
            r->plain.push_back(makeSurface(d, &c, r->pic.empty() ? 0 : r->pic[0].image));
        }
        return S_OK;
    }
    if (r->f.AutogenMipmap) { c.Usage |= D3DUSAGE_AUTOGENMIPMAP; c.MipLevels = util::computeMipLevelCount({ c.Width, c.Height, 1 }); }
    if (!r->pic.empty()) dev->NxGiven = (VkImage)r->pic[0].image;
    try {
        if (r->f.CubeMap) r->tex = new D3D9TextureCube(dev, &c, false);
        else if (r->f.Volume) r->tex = new D3D9Texture3D(dev, &c, false);
        else r->tex = new D3D9Texture2D(dev, &c, false, nullptr);
    } catch (...) { dev->NxGiven = VK_NULL_HANDLE; throw; }
    dev->NxGiven = VK_NULL_HANDLE;
    dev->IncrementLosableCounter();
    D3D9CommonTexture *t = GetCommonTexture(r->tex.ptr());
    r->mips = t->Desc()->MipLevels;
    if (r->pic.empty()) d->fresh()->InitTexture(t);
    t->ClearDirtyBoxes();
    return S_OK;
}
FN(CreateResource, D3DDDIARG_CREATERESOURCE *a)
{
    NxNine *d = D(h);
    Res *r = new Res;
    HRESULT hr;
    try { hr = makeResource(d, r, a); }
    catch (const DxvkError &e) { ERR("9: %s", e.message().c_str()); hr = E_OUTOFMEMORY; }
    catch (...) { hr = E_OUTOFMEMORY; }
    if (FAILED(hr)) {
        ERR("9: picture %ux%u format %u pool %u flags %x surfaces %u mips %u samples %u: 0x%08lx", a->pSurfList[0].Width, a->pSurfList[0].Height, a->Format, a->Pool, a->Flags.Value,
            a->SurfCount, a->MipLevels, a->MultisampleType, hr);
        DestroyResource(h, r);
        return hr;
    }
    FEW(40, "9: made %p: %ux%u format %u pool %u flags %x surfaces %u mips %u samples %u", (void *)r, a->pSurfList[0].Width, a->pSurfList[0].Height, a->Format, a->Pool, a->Flags.Value,
        a->SurfCount, a->MipLevels, a->MultisampleType);
    a->hResource = r;
    return S_OK;
}
FN(OpenResource, D3DDDIARG_OPENRESOURCE *a)
{
    NxNine *d = D(h);
    NX9_DESC n; NX9_PIC p;
    if (a->NumAllocations != 1) { ERR("9: open: %u allocations", a->NumAllocations); return E_INVALIDARG; }
    HRESULT hr = nx9_open(d->k, a->pOpenAllocationInfo->pPrivateDriverData, a->pOpenAllocationInfo->PrivateDriverDataSize, &n, &p);
    if (FAILED(hr)) return hr;
    p.alloc = a->pOpenAllocationInfo->hAllocation;
    Res *r = new Res;
    r->rt = a->hResource; r->opened = true; r->pic.push_back(p); r->fmt = D3D9Format(nx9_d3dfmt(n.dxgi)); r->w = n.w; r->h = n.h; r->mips = n.mips; r->f.RenderTarget = 1; r->f.SharedResource = 1; r->f.Texture = 1;
    D3D9_COMMON_TEXTURE_DESC c = { };
    c.Width = n.w; c.Height = n.h; c.Depth = 1; c.ArraySize = 1; c.MipLevels = n.mips; c.Usage = D3DUSAGE_RENDERTARGET; c.Format = r->fmt; c.Pool = D3DPOOL_DEFAULT; c.IsLockable = true;
    d->dev->NxGiven = (VkImage)p.image;
    try { r->tex = new D3D9Texture2D(d->dev.ptr(), &c, false, nullptr); }
    catch (const DxvkError &e) { ERR("9: %s", e.message().c_str()); hr = E_FAIL; }
    d->dev->NxGiven = VK_NULL_HANDLE;
    if (FAILED(hr)) { DestroyResource(h, r); return hr; }
    d->dev->IncrementLosableCounter();
    GetCommonTexture(r->tex.ptr())->ClearDirtyBoxes();
    a->hResource = r;
    return S_OK;
}
FN(Lock, D3DDDIARG_LOCK *a)
{
    NxNine *d = D(h); Res *r = R(a->hResource);
    if (a->Flags.NotifyOnly) return S_OK;
    if (!r->sys.empty()) {
        if (a->SubResourceIndex >= r->sys.size()) return E_INVALIDARG;
        const Sys &s = r->sys[a->SubResourceIndex];
        uint8_t *p = s.p;
        if (a->Flags.RangeValid) p += a->Range.Offset;
        else if (a->Flags.AreaValid) p = const_cast<uint8_t *>(d->at(s, d->info(r->fmt), a->Area.left, a->Area.top, 0));
        else if (a->Flags.BoxValid) p = const_cast<uint8_t *>(d->at(s, d->info(r->fmt), a->Box.Left, a->Box.Top, a->Box.Front));
        a->pSurfData = p; a->Pitch = s.pitch; a->SlicePitch = s.slice;
        return S_OK;
    }
    DWORD f = (a->Flags.ReadOnly ? D3DLOCK_READONLY : 0) | (a->Flags.NoOverwrite ? D3DLOCK_NOOVERWRITE : 0) | (a->Flags.Discard ? D3DLOCK_DISCARD : 0) | (a->Flags.DoNotWait ? D3DLOCK_DONOTWAIT : 0);
    if (D3D9CommonBuffer *b = r->buf()) {
        void *p = nullptr;
        UINT o = a->Flags.RangeValid ? a->Range.Offset : 0, n = a->Flags.RangeValid ? a->Range.Size : 0;
        HRESULT hr = d->dev->LockBuffer(b, o, n, &p, f);
        a->pSurfData = p; a->Pitch = b->Desc()->Size; a->SlicePitch = 0;
        return hr;
    }
    UINT sub = a->SubResourceIndex; D3D9CommonTexture *t = r->common(sub);
    if (!t) return E_INVALIDARG;
    D3DBOX box, *pb = nullptr;
    if (a->Flags.AreaValid) { box = { UINT(a->Area.left), UINT(a->Area.top), UINT(a->Area.right), UINT(a->Area.bottom), 0, 1 }; pb = &box; }
    else if (a->Flags.BoxValid) { box = { a->Box.Left, a->Box.Top, a->Box.Right, a->Box.Bottom, a->Box.Front, a->Box.Back }; pb = &box; }
    D3DLOCKED_BOX l = { };
    HRESULT hr = d->dev->LockImage(t, sub / r->mips, sub % r->mips, &l, pb, f);
    a->pSurfData = l.pBits; a->Pitch = l.RowPitch; a->SlicePitch = l.SlicePitch;
    if (FAILED(hr)) FEW(5, "9: lock %p part %u flags %x: 0x%08lx", (void *)r, a->SubResourceIndex, a->Flags.Value, hr);
    return hr;
}
FN(Unlock, const D3DDDIARG_UNLOCK *a)
{
    NxNine *d = D(h); Res *r = R(a->hResource);
    if (a->Flags.NotifyOnly || !r->sys.empty()) return S_OK;
    if (D3D9CommonBuffer *b = r->buf()) return d->dev->UnlockBuffer(b);
    UINT sub = a->SubResourceIndex; D3D9CommonTexture *t = r->common(sub);
    return t ? d->dev->UnlockImage(t, sub / r->mips, sub % r->mips) : E_INVALIDARG;
}

// ---- copies
FN(TexBlt, const D3DDDIARG_TEXBLT *a)
{
    NxNine *d = D(h); Res *t = R(a->hDstResource), *s = R(a->hSrcResource);
    if (t->tex == nullptr || s->sys.empty()) { FEW(5, "9: TexBlt between %p and %p", (void *)s, (void *)t); return S_OK; }
    D3D9CommonTexture *c = GetCommonTexture(t->tex.ptr());
    auto fi = d->info(t->fmt);
    UINT smips = t->f.CubeMap ? UINT(s->sys.size()) / 6 : UINT(s->sys.size()), face = t->f.CubeMap ? a->CubeMapFace : 0, skip = 0;
    if (!smips) return E_INVALIDARG;
    while (skip + 1 < smips && s->sys[face * smips + skip].w > t->w) skip++;
    UINT n = t->f.AutogenMipmap ? 1 : t->mips;
    for (UINT i = 0; i < n && i + skip < smips; i++) {
        const Sys &m = s->sys[face * smips + skip + i];
        UINT l = i + skip, up = (1u << l) - 1;
        UINT x0 = a->SrcRect.left >> l, y0 = a->SrcRect.top >> l, x1 = std::min(m.w, (UINT(a->SrcRect.right) + up) >> l), y1 = std::min(m.h, (UINT(a->SrcRect.bottom) + up) >> l);
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        x0 = alignDown(x0, fi->blockSize.width); y0 = alignDown(y0, fi->blockSize.height);
        d->upload(c, face * t->mips + i, d->at(m, fi, x0, y0, 0), m.pitch, m.slice, { int32_t(a->DstPoint.x >> i), int32_t(a->DstPoint.y >> i), 0 }, { x1 - x0, y1 - y0, 1 });
    }
    return S_OK;
}
FN(VolBlt, const D3DDDIARG_VOLUMEBLT *a)
{
    NxNine *d = D(h); Res *t = R(a->hDstResource), *s = R(a->hSrcResource);
    if (t->tex == nullptr || s->sys.empty()) return S_OK;
    auto fi = d->info(t->fmt);
    for (UINT i = 0; i < t->mips && i < s->sys.size(); i++) {
        const Sys &m = s->sys[i]; UINT up = (1u << i) - 1;
        UINT x0 = a->SrcBox.Left >> i, y0 = a->SrcBox.Top >> i, z0 = a->SrcBox.Front >> i;
        UINT x1 = std::max(x0 + 1, std::min(m.w, (a->SrcBox.Right + up) >> i)), y1 = std::max(y0 + 1, std::min(m.h, (a->SrcBox.Bottom + up) >> i)), z1 = std::max(z0 + 1, std::min(m.d, (a->SrcBox.Back + up) >> i));
        d->upload(GetCommonTexture(t->tex.ptr()), i, d->at(m, fi, x0, y0, z0), m.pitch, m.slice, { int32_t(a->DstX >> i), int32_t(a->DstY >> i), int32_t(a->DstZ >> i) }, { x1 - x0, y1 - y0, z1 - z0 });
    }
    return S_OK;
}
FN(BufBlt, const D3DDDIARG_BUFFERBLT *a)
{
    NxNine *d = D(h); Res *t = R(a->hDstResource), *s = R(a->hSrcResource); D3D9CommonBuffer *b = t->buf();
    if (!b || s->sys.empty()) { FEW(5, "9: BufBlt between %p and %p", (void *)s, (void *)t); return S_OK; }
    return d->fill(b, a->Offset, s->sys[0].p + a->SrcRange.Offset, a->SrcRange.Size);
}
FN(Blt, const D3DDDIARG_BLT *a)
{
    NxNine *d = D(h); Res *t = R(a->hDstResource), *s = R(a->hSrcResource);
    bool ts = !t->sys.empty(), ss = !s->sys.empty();
    HRESULT hr = S_OK;
    d->back(t);
    FEW(12, "9: blt %p/%u %ld,%ld-%ld,%ld to %p/%u %ld,%ld-%ld,%ld flags %x", (void *)s, a->SrcSubResourceIndex, a->SrcRect.left, a->SrcRect.top, a->SrcRect.right, a->SrcRect.bottom,
        (void *)t, a->DstSubResourceIndex, a->DstRect.left, a->DstRect.top, a->DstRect.right, a->DstRect.bottom, a->Flags.Value);
    if (ts && ss) {
        const Sys &f = s->sys[a->SrcSubResourceIndex], &o = t->sys[a->DstSubResourceIndex]; auto fi = d->info(s->fmt);
        UINT rows = (a->SrcRect.bottom - a->SrcRect.top + fi->blockSize.height - 1) / fi->blockSize.height, n = (a->SrcRect.right - a->SrcRect.left + fi->blockSize.width - 1) / fi->blockSize.width * fi->elementSize;
        for (UINT y = 0; y < rows; y++) memcpy(const_cast<uint8_t *>(d->at(o, fi, a->DstRect.left, a->DstRect.top, 0)) + size_t(y) * o.pitch, d->at(f, fi, a->SrcRect.left, a->SrcRect.top, 0) + size_t(y) * f.pitch, n);
    } else if (ts) hr = d->readBack(s, a->SrcSubResourceIndex, a->SrcRect, t, a->DstSubResourceIndex, a->DstRect);
    else if (ss) {
        UINT sub = a->DstSubResourceIndex; D3D9CommonTexture *c = t->common(sub); const Sys &m = s->sys[a->SrcSubResourceIndex];
        if (c) d->upload(c, sub, d->at(m, d->info(t->fmt), a->SrcRect.left, a->SrcRect.top, 0), m.pitch, m.slice, { a->DstRect.left, a->DstRect.top, 0 },
                         { UINT(a->SrcRect.right - a->SrcRect.left), UINT(a->SrcRect.bottom - a->SrcRect.top), 1 });
    } else {
        Com<IDirect3DSurface9> x = s->surf(a->SrcSubResourceIndex), y = t->surf(a->DstSubResourceIndex);
        hr = x == nullptr || y == nullptr ? E_INVALIDARG : d->dev->StretchRect(x.ptr(), &a->SrcRect, y.ptr(), &a->DstRect, a->Flags.Linear ? D3DTEXF_LINEAR : D3DTEXF_POINT);
        if (FAILED(hr)) FEW(5, "9: copy: 0x%08lx", hr);
    }
    if (a->Flags.EndPresentToDwm || (t->opened && !a->Flags.BeginPresentToDwm && !a->Flags.ContinuePresentToDwm)) d->finish();
    return hr;
}
FN(ColorFill, const D3DDDIARG_COLORFILL *a)
{
    NxNine *d = D(h); Res *t = R(a->hResource);
    d->back(t);
    Com<IDirect3DSurface9> s = t->sys.empty() ? t->surf(a->SubResourceIndex) : nullptr;
    if (s == nullptr) { FEW(3, "9: ColorFill of memory"); return S_OK; }
    HRESULT hr = d->dev->ColorFill(s.ptr(), &a->DstRect, a->Color);
    if (a->Flags.PresentToDwm) d->finish();
    return hr;
}
FN(GenerateMips, const D3DDDIARG_GENERATEMIPSUBLEVELS *a)
{
    Res *t = R(a->hResource);
    if (t->tex != nullptr) { t->tex->SetAutoGenFilterType(D3DTEXTUREFILTERTYPE(a->Filter)); t->tex->GenerateMipSubLevels(); }
    return S_OK;
}

// ---- states
FN(SetRenderState, const D3DDDIARG_RENDERSTATE *a)
{
    if (UINT(a->State) == 62) return a->Value ? D(h)->dev->BeginScene() : D(h)->dev->EndScene();
    return D(h)->dev->SetRenderState(D3DRENDERSTATETYPE(a->State), a->Value);
}
FN(SetTss, const D3DDDIARG_TEXTURESTAGESTATE *a)
{
    D3DSAMPLERSTATETYPE s;
    switch (UINT(a->State)) {
    case 0: case 12: return S_OK;
    case 13: s = D3DSAMP_ADDRESSU; break;
    case 14: s = D3DSAMP_ADDRESSV; break;
    case 25: s = D3DSAMP_ADDRESSW; break;
    case 15: s = D3DSAMP_BORDERCOLOR; break;
    case 16: s = D3DSAMP_MAGFILTER; break;
    case 17: s = D3DSAMP_MINFILTER; break;
    case 18: s = D3DSAMP_MIPFILTER; break;
    case 19: s = D3DSAMP_MIPMAPLODBIAS; break;
    case 20: s = D3DSAMP_MAXMIPLEVEL; break;
    case 21: s = D3DSAMP_MAXANISOTROPY; break;
    case 29: s = D3DSAMP_SRGBTEXTURE; break;
    case 30: s = D3DSAMP_ELEMENTINDEX; break;
    case 31: s = D3DSAMP_DMAPOFFSET; break;
    default: return D(h)->dev->SetTextureStageState(a->Stage, D3DTEXTURESTAGESTATETYPE(a->State), a->Value);
    }
    return D(h)->dev->SetSamplerState(a->Stage, s, a->Value);
}
FN(SetTexture, UINT stage, HANDLE t) { return D(h)->dev->SetTexture(stage, t ? R(t)->tex.ptr() : nullptr); }
FN(SetPs, HANDLE s) { return D(h)->dev->SetPixelShader(static_cast<IDirect3DPixelShader9 *>(s)); }
FN(SetVs, HANDLE s) { return D(h)->dev->SetVertexShader(static_cast<IDirect3DVertexShader9 *>(s)); }
FN(SetDecl, HANDLE s) { return D(h)->dev->SetVertexDeclaration(static_cast<IDirect3DVertexDeclaration9 *>(s)); }
FN(SetPsF, const D3DDDIARG_SETPIXELSHADERCONST *a, const FLOAT *v) { return D(h)->dev->SetPixelShaderConstantF(a->Register, v, a->Count); }
FN(SetPsI, const D3DDDIARG_SETPIXELSHADERCONSTI *a, const INT *v) { return D(h)->dev->SetPixelShaderConstantI(a->Register, v, a->Count); }
FN(SetPsB, const D3DDDIARG_SETPIXELSHADERCONSTB *a, const BOOL *v) { return D(h)->dev->SetPixelShaderConstantB(a->Register, v, a->Count); }
FN(SetVsF, const D3DDDIARG_SETVERTEXSHADERCONST *a, const void *v) { return D(h)->dev->SetVertexShaderConstantF(a->Register, static_cast<const float *>(v), a->Count); }
FN(SetVsI, const D3DDDIARG_SETVERTEXSHADERCONSTI *a, const INT *v) { return D(h)->dev->SetVertexShaderConstantI(a->Register, v, a->Count); }
FN(SetVsB, const D3DDDIARG_SETVERTEXSHADERCONSTB *a, const BOOL *v) { return D(h)->dev->SetVertexShaderConstantB(a->Register, v, a->Count); }
FN(CreateVs, D3DDDIARG_CREATEVERTEXSHADERFUNC *a, const UINT *code)
{
    IDirect3DVertexShader9 *s = nullptr;
    HRESULT hr = D(h)->dev->CreateVertexShader(reinterpret_cast<const DWORD *>(code), &s);
    if (FAILED(hr)) FEW(5, "9: vertex shader of %u bytes: 0x%08lx", a->Size, hr);
    a->ShaderHandle = s;
    return hr;
}
FN(CreatePs, D3DDDIARG_CREATEPIXELSHADER *a, const UINT *code)
{
    IDirect3DPixelShader9 *s = nullptr;
    HRESULT hr = D(h)->dev->CreatePixelShader(reinterpret_cast<const DWORD *>(code), &s);
    if (FAILED(hr)) FEW(5, "9: pixel shader of %u bytes: 0x%08lx", a->CodeSize, hr);
    a->ShaderHandle = s;
    return hr;
}
FN(CreateDecl, D3DDDIARG_CREATEVERTEXSHADERDECL *a, const D3DDDIVERTEXELEMENT *e)
{
    static_assert(sizeof(D3DDDIVERTEXELEMENT) == sizeof(D3DVERTEXELEMENT9));
    std::vector<D3DVERTEXELEMENT9> v;
    for (UINT i = 0; i < a->NumVertexElements && e[i].Stream != 0xFF; i++) v.push_back(*reinterpret_cast<const D3DVERTEXELEMENT9 *>(&e[i]));
    v.push_back(D3DDECL_END());
    IDirect3DVertexDeclaration9 *s = nullptr;
    HRESULT hr = D(h)->dev->CreateVertexDeclaration(v.data(), &s);
    if (FAILED(hr)) FEW(5, "9: vertex layout of %u: 0x%08lx", a->NumVertexElements, hr);
    a->ShaderHandle = s;
    return hr;
}
FN(DropShader, HANDLE s) { if (s) static_cast<IUnknown *>(s)->Release(); return S_OK; }
FN(SetStream, const D3DDDIARG_SETSTREAMSOURCE *a)
{
    NxNine *d = D(h); Res *r = R(a->hVertexBuffer);
    IDirect3DVertexBuffer9 *b = r ? r->vb.ptr() : nullptr;
    if (r && !r->sys.empty()) {                     // a buffer in ordinary memory
        if (a->Stream == 0) { d->umV = r->sys[0].p + a->Offset; d->umStride = a->Stride; d->vb0 = nullptr; return S_OK; }
        FEW(3, "9: vertices of stream %u in ordinary memory", a->Stream);
    }
    if (a->Stream == 0) { d->umV = nullptr; d->vb0 = b; d->vb0off = a->Offset; d->vb0stride = a->Stride; }
    return d->dev->SetStreamSource(a->Stream, b, a->Offset, a->Stride);
}
FN(SetStreamUm, const D3DDDIARG_SETSTREAMSOURCEUM *a, const void *p)
{
    if (a->Stream) { FEW(3, "9: program memory for stream %u", a->Stream); return S_OK; }
    D(h)->umV = static_cast<const uint8_t *>(p); D(h)->umStride = a->Stride;
    return S_OK;
}
FN(SetFreq, const D3DDDIARG_SETSTREAMSOURCEFREQ *a) { return D(h)->dev->SetStreamSourceFreq(a->Stream, a->Divider); }
FN(SetIndices, const D3DDDIARG_SETINDICES *a)
{
    NxNine *d = D(h); Res *r = R(a->hIndexBuffer);
    d->ibStride = a->Stride;
    if (r && !r->sys.empty()) { d->umI = r->sys[0].p; d->umIndex = a->Stride; return S_OK; }
    d->umI = nullptr;
    return d->dev->SetIndices(r ? r->ib.ptr() : nullptr);
}
FN(SetIndicesUm, UINT stride, const void *p) { D(h)->umI = static_cast<const uint8_t *>(p); D(h)->umIndex = stride; return S_OK; }
FN(SetVp, const D3DDDIARG_VIEWPORTINFO *a)
{
    D3DVIEWPORT9 v; D(h)->dev->GetViewport(&v);
    v.X = a->X; v.Y = a->Y; v.Width = a->Width; v.Height = a->Height;
    return D(h)->dev->SetViewport(&v);
}
FN(SetZ, const D3DDDIARG_ZRANGE *a) { D3DVIEWPORT9 v; D(h)->dev->GetViewport(&v); v.MinZ = a->MinZ; v.MaxZ = a->MaxZ; return D(h)->dev->SetViewport(&v); }
FN(SetScissor, const RECT *r) { return D(h)->dev->SetScissorRect(r); }
static D3DTRANSFORMSTATETYPE ts(UINT t) { return D3DTRANSFORMSTATETYPE(t == 1 ? 256 : t >= 4 && t <= 6 ? 253 + t : t); }
FN(SetTransform, const D3DDDIARG_SETTRANSFORM *a) { return D(h)->dev->SetTransform(ts(a->TransformType), &a->Matrix); }
FN(MulTransform, const D3DDDIARG_MULTIPLYTRANSFORM *a) { return D(h)->dev->MultiplyTransform(ts(a->TransformType), &a->Matrix); }
FN(SetMaterial, const D3DDDIARG_SETMATERIAL *a) { return D(h)->dev->SetMaterial(reinterpret_cast<const D3DMATERIAL9 *>(a)); }
FN(SetLight, const D3DDDIARG_SETLIGHT *a, const D3DDDI_LIGHT *l)
{
    if (a->DataType == D3DDDI_SETLIGHT_DATA) return D(h)->dev->SetLight(a->Index, reinterpret_cast<const D3DLIGHT9 *>(l));
    return D(h)->dev->LightEnable(a->Index, a->DataType == D3DDDI_SETLIGHT_ENABLE);
}
FN(CreateLight, const D3DDDIARG_CREATELIGHT *a) { return S_OK; }
FN(DropLight, const D3DDDIARG_DESTROYLIGHT *a) { return D(h)->dev->LightEnable(a->Index, FALSE); }
FN(SetClip, const D3DDDIARG_SETCLIPPLANE *a) { return D(h)->dev->SetClipPlane(a->Index, a->Plane); }
FN(SetRt, const D3DDDIARG_SETRENDERTARGET *a)
{
    NxNine *d = D(h);
    if (a->RenderTargetIndex == 0) d->rt0 = R(a->hRenderTarget);
    if (a->hRenderTarget) d->back(R(a->hRenderTarget), true);
    Com<IDirect3DSurface9> s = a->hRenderTarget ? R(a->hRenderTarget)->surf(a->SubResourceIndex) : nullptr;
    D3DVIEWPORT9 v; RECT r;
    d->dev->GetViewport(&v); d->dev->GetScissorRect(&r);
    HRESULT hr = d->dev->SetRenderTargetInternal(a->RenderTargetIndex, s.ptr());
    if (a->RenderTargetIndex == 0 && v.Width) { d->dev->SetViewport(&v); d->dev->SetScissorRect(&r); }        // Windows sends the new ones itself
    return hr;
}
FN(SetDs, const D3DDDIARG_SETDEPTHSTENCIL *a)
{
    Com<IDirect3DSurface9> s = a->hZBuffer ? R(a->hZBuffer)->surf(0) : nullptr;
    return D(h)->dev->SetDepthStencilSurface(s.ptr());
}
FN(StateSet, D3DDDIARG_STATESET *a)
{
    IDirect3DStateBlock9 *b = static_cast<IDirect3DStateBlock9 *>(a->hStateSet);
    HRESULT hr = S_OK;
    switch (a->Operation) {
    case 0: return D(h)->dev->BeginStateBlock();
    case 1: b = nullptr; hr = D(h)->dev->EndStateBlock(&b); a->hStateSet = b; return hr;
    case 2: if (b) b->Release(); return S_OK;
    case 3: return b ? b->Apply() : S_OK;
    case 4: return b ? b->Capture() : S_OK;
    case 5: b = nullptr; hr = D(h)->dev->CreateStateBlock(a->StateBlockType, &b); a->hStateSet = b; return hr;
    }
    return E_INVALIDARG;
}

// ---- drawing
FN(Clear, const D3DDDIARG_CLEAR *a, UINT n, const RECT *r)
{
    return D(h)->dev->Clear(n, n ? reinterpret_cast<const D3DRECT *>(r) : nullptr, a->Flags & 7, a->FillColor, a->FillDepth, a->FillStencil);
}
FN(Draw, const D3DDDIARG_DRAWPRIMITIVE *a, const UINT *)
{
    NxNine *d = D(h);
    if (d->umV) return d->dev->DrawPrimitiveUP(a->PrimitiveType, a->PrimitiveCount, d->umV + size_t(a->VStart) * d->umStride, d->umStride);
    return d->dev->DrawPrimitive(a->PrimitiveType, a->VStart, a->PrimitiveCount);
}
FN(Draw2, const D3DDDIARG_DRAWPRIMITIVE2 *a)
{
    NxNine *d = D(h);
    if (d->umV) return d->dev->DrawPrimitiveUP(a->PrimitiveType, a->PrimitiveCount, d->umV + a->FirstVertexOffset, d->umStride);
    d->dev->SetStreamSource(0, d->vb0, d->vb0off + a->FirstVertexOffset, d->vb0stride);
    HRESULT hr = d->dev->DrawPrimitive(a->PrimitiveType, 0, a->PrimitiveCount);
    d->dev->SetStreamSource(0, d->vb0, d->vb0off, d->vb0stride);
    return hr;
}
static HRESULT mixed(NxNine *d) { FEW(5, "9: vertices %s, indices %s: left out", d->umV ? "from the program" : "in a buffer", d->umI ? "from the program" : "in a buffer"); return S_OK; }
FN(DrawI, const D3DDDIARG_DRAWINDEXEDPRIMITIVE *a)
{
    NxNine *d = D(h);
    if (!d->umV && !d->umI) return d->dev->DrawIndexedPrimitive(a->PrimitiveType, a->BaseVertexIndex, a->MinIndex, a->NumVertices, a->StartIndex, a->PrimitiveCount);
    if (!d->umV || !d->umI) return mixed(d);
    return d->dev->DrawIndexedPrimitiveUP(a->PrimitiveType, a->MinIndex, a->NumVertices, a->PrimitiveCount, d->umI + size_t(a->StartIndex) * d->umIndex, d->umIndex == 4 ? D3DFMT_INDEX32 : D3DFMT_INDEX16,
                                          d->umV + ptrdiff_t(a->BaseVertexIndex) * ptrdiff_t(d->umStride), d->umStride);
}
FN(DrawI2, const D3DDDIARG_DRAWINDEXEDPRIMITIVE2 *a, UINT stride, const void *ib, const UINT *)
{
    NxNine *d = D(h);
    if (ib) { d->umI = static_cast<const uint8_t *>(ib); d->umIndex = stride; }
    if (d->umV && d->umI) return d->dev->DrawIndexedPrimitiveUP(a->PrimitiveType, a->MinIndex, a->NumVertices, a->PrimitiveCount, d->umI + a->StartIndexOffset, d->umIndex == 4 ? D3DFMT_INDEX32 : D3DFMT_INDEX16,
                                                                d->umV + a->BaseVertexOffset, d->umStride);
    if (d->umV || d->umI) return mixed(d);
    d->dev->SetStreamSource(0, d->vb0, d->vb0off + a->BaseVertexOffset, d->vb0stride);
    HRESULT hr = d->dev->DrawIndexedPrimitive(a->PrimitiveType, 0, a->MinIndex, a->NumVertices, a->StartIndexOffset / std::max(1u, d->ibStride), a->PrimitiveCount);
    d->dev->SetStreamSource(0, d->vb0, d->vb0off, d->vb0stride);
    return hr;
}

// ---- questions to the GPU
FN(CreateQuery, D3DDDIARG_CREATEQUERY *a)
{
    IDirect3DQuery9 *q = nullptr;
    HRESULT hr = D(h)->dev->CreateQuery(D3DQUERYTYPE(a->QueryType), &q);
    if (FAILED(hr)) FEW(5, "9: query %u: 0x%08lx", a->QueryType, hr);
    a->hQuery = q;
    return hr;
}
FN(DropQuery, const HANDLE q) { if (q) static_cast<IDirect3DQuery9 *>(q)->Release(); return S_OK; }
FN(IssueQuery, const D3DDDIARG_ISSUEQUERY *a) { return static_cast<IDirect3DQuery9 *>(a->hQuery)->Issue(a->Flags.Begin ? D3DISSUE_BEGIN : D3DISSUE_END); }
FN(QueryData, const D3DDDIARG_GETQUERYDATA *a)
{
    IDirect3DQuery9 *q = static_cast<IDirect3DQuery9 *>(a->hQuery);
    if (q->GetType() == D3DQUERYTYPE_EVENT) {
        bool b = false; HRESULT hr = q->GetData(&b, sizeof(b), D3DGETDATA_FLUSH);
        if (a->pData) *static_cast<BOOL *>(a->pData) = hr == S_OK;
        return hr;
    }
    return q->GetData(a->pData, a->pData ? q->GetDataSize() : 0, D3DGETDATA_FLUSH);
}
FN(GetInfo, UINT, void *, UINT) { return S_FALSE; }
FN(Validate, D3DDDIARG_VALIDATETEXTURESTAGESTATE *a) { a->NumPasses = 1; return S_OK; }
FN(Residency, const D3DDDIARG_QUERYRESOURCERESIDENCY *) { return S_OK; }

// ---- to the screen
FN(SetMode, const D3DDDIARG_SETDISPLAYMODE *a)
{
    Res *r = R(a->hResource);
    if (a->SubResourceIndex >= r->pic.size()) return E_INVALIDARG;
    D3DDDICB_SETDISPLAYMODE m = { }; m.hPrimaryAllocation = r->pic[a->SubResourceIndex].alloc;
    HRESULT hr = D(h)->cb.pfnSetDisplayModeCb(D(h)->rt, &m);
    INFO("9: screen mode %ux%u: 0x%08lx", r->w, r->h, hr);
    return hr;
}
static HRESULT windowCopy(NxNine *d, Res *s, UINT i, D3DKMT_HANDLE &from)
{
    Com<IDirect3DSurface9> src = s->surf(i);
    if (src == nullptr) return E_INVALIDARG;
    unsigned x = 88; if (!dxgiOf(s->fmt, x) || x == 10 || x == 24) x = 88;
    D3D9_COMMON_TEXTURE_DESC c = { };
    c.Width = s->w; c.Height = s->h; c.Depth = c.ArraySize = c.MipLevels = 1; c.Usage = D3DUSAGE_RENDERTARGET; c.Pool = D3DPOOL_DEFAULT; c.Format = D3D9Format(nx9_d3dfmt(x)); c.IsLockable = true;
    HRESULT hr;
    if (s->win.size() < 3) {
        NX9_DESC n = { }; NX9_PIC p;
        n.w = s->w; n.h = s->h; n.dxgi = x; n.bind = 0x28; n.mips = n.layers = 1; n.linear = 1;
        if (FAILED(hr = nx9_make(d->k, nullptr, &n, 1, &p, nullptr))) return hr;
        s->win.push_back(p);
        s->winSurf.push_back(makeSurface(d, &c, p.image));
        s->winAt = UINT(s->win.size()) - 1;
    } else s->winAt = (s->winAt + 1) % 3;
    d->hold(s->winTicket[s->winAt]);
    from = s->win[s->winAt].alloc;
    return d->dev->StretchRect(src.ptr(), nullptr, s->winSurf[s->winAt].ptr(), nullptr, D3DTEXF_NONE);
}
FN(Present, const D3DDDIARG_PRESENT *a)
{
    NxNine *d = D(h); Res *s = R(a->hSrcResource), *t = R(a->hDstResource);
    UINT i = a->SrcSubResourceIndex, j = a->DstSubResourceIndex;
    HRESULT hr;
    FEW(6, "9: present %p/%u to %p/%u flags %x interval %u", (void *)s, i, (void *)t, j, a->Flags.Value, a->FlipInterval);
    if (s && !s->scan.empty() && i < s->pic.size()) {
        unsigned fit = 0;
        d->waitOff(s->pic[i].name, &fit);
        d->toPanel(s, i, fit);
    }
    if (s && s->out != nullptr) {
        if (FAILED(hr = d->dev->StretchRect(s->surf(0).ptr(), nullptr, s->out.ptr(), nullptr, D3DTEXF_NONE))) FEW(5, "9: copy to the shared picture: 0x%08lx", hr);
    }
    D3DKMT_HANDLE from = s && i < s->pic.size() ? s->pic[i].alloc : 0;
    if (s && s->pic.empty() && FAILED(hr = windowCopy(d, s, i, from))) return hr;
    if (FAILED(hr = d->finish())) return hr;
    D3DDDICB_PRESENT p = { };
    p.hSrcAllocation = from;
    p.hDstAllocation = t && j < t->pic.size() ? t->pic[j].alloc : 0;
    p.hContext = nx9_ctx(d->k);
    hr = d->cb.pfnPresentCb(d->rt, &p);
    if (FAILED(hr)) FEW(5, "9: present 0x%x to 0x%x: 0x%08lx", p.hSrcAllocation, p.hDstAllocation, hr);
    // One shared picture of several (full screen composed by Windows): the compositor reads it itself, although Windows calls it a copy
    if (s && s->f.SharedResource && s->scan.empty() && s->pic.size() == 1 && SUCCEEDED(hr)) s->away = true;
    else if (a->Flags.Blt && s && SUCCEEDED(hr)) {
        if (!s->pic.empty()) d->back(s);            // presented twice without being drawn on
        int none = 0; HANDLE ev = nx9_tell(d->k, 0, &none);
        if (s->pic.empty()) { if (ev) { if (s->winTicket[s->winAt]) CloseHandle(s->winTicket[s->winAt]); s->winTicket[s->winAt] = ev; } }
        else { s->ticket = ev; if (s == d->rt0) d->back(s); }
    }
    // Two pictures ahead of the GPU at most: less delay, and fewer addresses used by a 32-bit program (each picture holds its own constants and new textures)
    constexpr uint64_t ahead = 2;
    if (d->doneAt > ahead) d->done->wait(d->doneAt - ahead);
    if (a->Flags.Flip && s && s->scan.empty() && s->pic.size() > 1) d->waitOff(s->pic[(i + 1) % s->pic.size()].name, nullptr);    // the one drawn next
    return hr;
}
// Windows calls this for every question to the GPU that is not answered yet, four times per picture in CS:GO. DXVK decides when it is worth it, as for its own questions; it always hands over when the GPU has nothing left to do
static HRESULT APIENTRY Flush(HANDLE h) { D(h)->dev->ConsiderFlush(GpuFlushType::ImplicitSynchronization); return S_OK; }

static HRESULT APIENTRY DestroyDevice(HANDLE h)
{
    NxNine *d = D(h);
    INFO("9: device ends after %llu pictures", (unsigned long long)d->doneAt);
    d->idle();
    d->dev->GetDXVKDevice()->waitForIdle();
    d->done->wait(d->doneAt);
    d->dev = nullptr;
    nx9_free(d->k);
    delete d;
    return S_OK;
}
static HRESULT APIENTRY CreateDevice(HANDLE ha, D3DDDIARG_CREATEDEVICE *a)
{
    Adapter *ad = static_cast<Adapter *>(ha);
    INFO("9: device: interface %x version %x flags %x", a->Interface, a->Version, a->Flags.Value);
    NxNine *d = new NxNine;
    d->ad = ad; d->rt = a->hDevice; d->cb = *a->pCallbacks;
    HRESULT hr = E_FAIL;
    if (!(d->k = nx9_new(a->hDevice, ad->rt, a->pCallbacks))) { delete d; return E_FAIL; }
    try {
        D3D9Adapter *x = ad->api->GetAdapter(0);
        auto da = x->GetDXVKAdapter();
        auto dd = da->createDevice();
        d->dev = new D3D9DeviceEx(ad->api.ptr(), x, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE | D3DCREATE_MULTITHREADED, dd);
        d->init();
        if (nx9_vulkan(d->k, (void *)ad->vk.gipa, ad->inst, da->handle(), dd->handle())) hr = nx9_context(d->k);
        else ERR("9: Vulkan functions missing");
    } catch (const DxvkError &e) { ERR("9: %s", e.message().c_str()); }
    if (FAILED(hr)) { ERR("9: device: 0x%08lx", hr); d->dev = nullptr; nx9_free(d->k); delete d; return hr; }
    D3DDDI_DEVICEFUNCS *f = a->pDeviceFuncs;
#define N(x) stub<__COUNTER__>(f->x, #x);
    N(pfnDrawRectPatch) N(pfnDrawTriPatch) N(pfnSetPriority) N(pfnUpdatePalette) N(pfnSetPalette) N(pfnSetConvolutionKernelMono) N(pfnComposeRects) N(pfnDepthFill)
    N(pfnCreateDecodeDevice) N(pfnDestroyDecodeDevice) N(pfnSetDecodeRenderTarget) N(pfnDecodeBeginFrame) N(pfnDecodeEndFrame) N(pfnDecodeExecute) N(pfnDecodeExtensionExecute)
    N(pfnCreateVideoProcessDevice) N(pfnDestroyVideoProcessDevice) N(pfnVideoProcessBeginFrame) N(pfnVideoProcessEndFrame) N(pfnSetVideoProcessRenderTarget) N(pfnVideoProcessBlt)
    N(pfnCreateExtensionDevice) N(pfnDestroyExtensionDevice) N(pfnExtensionExecute) N(pfnCreateOverlay) N(pfnUpdateOverlay) N(pfnFlipOverlay) N(pfnGetOverlayColorControls)
    N(pfnSetOverlayColorControls) N(pfnDestroyOverlay) N(pfnGetCaptureAllocationHandle) N(pfnCaptureToSysMem) N(pfnUpdateWInfo)
    N(pfnCreateVideoProcessor) N(pfnSetVideoProcessBltState) N(pfnGetVideoProcessBltStatePrivate) N(pfnSetVideoProcessStreamState) N(pfnGetVideoProcessStreamStatePrivate) N(pfnVideoProcessBltHD)
    N(pfnDestroyVideoProcessor) N(pfnCreateAuthenticatedChannel) N(pfnAuthenticatedChannelKeyExchange) N(pfnQueryAuthenticatedChannel) N(pfnConfigureAuthenticatedChannel)
    N(pfnDestroyAuthenticatedChannel) N(pfnCreateCryptoSession) N(pfnCryptoSessionKeyExchange) N(pfnDestroyCryptoSession) N(pfnEncryptionBlt) N(pfnGetPitch) N(pfnStartSessionKeyRefresh)
    N(pfnFinishSessionKeyRefresh) N(pfnGetEncryptionBltKey) N(pfnDecryptionBlt) N(pfnResolveSharedResource)
#undef N
    f->pfnLockAsync = nullptr; f->pfnUnlockAsync = nullptr; f->pfnRename = nullptr;       // Windows then calls from the program's own thread; DXVK has a thread of its own
    f->pfnSetRenderState = SetRenderState; f->pfnSetTextureStageState = SetTss; f->pfnSetTexture = SetTexture; f->pfnValidateDevice = Validate;
    f->pfnSetPixelShader = SetPs; f->pfnSetPixelShaderConst = SetPsF; f->pfnSetPixelShaderConstI = SetPsI; f->pfnSetPixelShaderConstB = SetPsB;
    f->pfnSetVertexShaderFunc = SetVs; f->pfnSetVertexShaderConst = SetVsF; f->pfnSetVertexShaderConstI = SetVsI; f->pfnSetVertexShaderConstB = SetVsB; f->pfnSetVertexShaderDecl = SetDecl;
    f->pfnCreateVertexShaderFunc = CreateVs; f->pfnDeleteVertexShaderFunc = DropShader; f->pfnCreatePixelShader = CreatePs; f->pfnDeletePixelShader = DropShader;
    f->pfnCreateVertexShaderDecl = CreateDecl; f->pfnDeleteVertexShaderDecl = DropShader;
    f->pfnSetStreamSource = SetStream; f->pfnSetStreamSourceUm = SetStreamUm; f->pfnSetStreamSourceFreq = SetFreq; f->pfnSetIndices = SetIndices; f->pfnSetIndicesUm = SetIndicesUm;
    f->pfnDrawPrimitive = Draw; f->pfnDrawPrimitive2 = Draw2; f->pfnDrawIndexedPrimitive = DrawI; f->pfnDrawIndexedPrimitive2 = DrawI2; f->pfnClear = Clear;
    f->pfnTexBlt = TexBlt; f->pfnVolBlt = VolBlt; f->pfnBufBlt = BufBlt; f->pfnBlt = Blt; f->pfnColorFill = ColorFill; f->pfnGenerateMipSubLevels = GenerateMips;
    f->pfnStateSet = StateSet; f->pfnSetViewport = SetVp; f->pfnSetZRange = SetZ; f->pfnSetScissorRect = SetScissor; f->pfnSetTransform = SetTransform; f->pfnMultiplyTransform = MulTransform;
    f->pfnSetMaterial = SetMaterial; f->pfnSetLight = SetLight; f->pfnCreateLight = CreateLight; f->pfnDestroyLight = DropLight; f->pfnSetClipPlane = SetClip; f->pfnGetInfo = GetInfo;
    f->pfnLock = Lock; f->pfnUnlock = Unlock; f->pfnCreateResource = CreateResource; f->pfnDestroyResource = DestroyResource; f->pfnOpenResource = OpenResource;
    f->pfnSetDisplayMode = SetMode; f->pfnPresent = Present; f->pfnFlush = Flush; f->pfnSetRenderTarget = SetRt; f->pfnSetDepthStencil = SetDs;
    f->pfnCreateQuery = CreateQuery; f->pfnDestroyQuery = DropQuery; f->pfnIssueQuery = IssueQuery; f->pfnGetQueryData = QueryData; f->pfnDestroyDevice = DestroyDevice;
    f->pfnQueryResourceResidency = Residency;
    a->hDevice = d;
    return S_OK;
}

// ---- what this GPU can do
static UINT fourcc(const char *s) { return UINT(uint8_t(s[0])) | UINT(uint8_t(s[1])) << 8 | UINT(uint8_t(s[2])) << 16 | UINT(uint8_t(s[3])) << 24; }
static void listFormats(Adapter *ad)
{
    static const UINT plain[] = { 20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36, 40,41, 50,51,52, 60,61,62,63,64,65,67, 70,71,73,75,77,79,80,81,82,83,84,85, 110,111,112,113,114,115,116,117 };
    static const char *const cc[] = { "UYVY", "RGBG", "YUY2", "GRGB", "DXT1", "DXT2", "DXT3", "DXT4", "DXT5", "NV12", "YV12", "ATI1", "ATI2", "INTZ", "DF16", "DF24", "NULL", "RESZ", "ATOC" };
    std::vector<UINT> all(std::begin(plain), std::end(plain));
    for (auto c : cc) all.push_back(fourcc(c));
    D3D9Adapter *x = ad->api->GetAdapter(0);
    const D3D9Format scr = D3D9Format::X8R8G8B8;
    for (UINT f : all) {
        D3D9Format e = D3D9Format(f);
        auto can = [&] (DWORD use, D3DRESOURCETYPE t) { return x->CheckDeviceFormat(D3DDEVTYPE_HAL, scr, use, t, e) == D3D_OK; };
        bool screen = f == 21 || f == 22;
        FORMATOP o = { }; o.Format = ::D3DDDIFORMAT(f);
        DWORD &p = (DWORD &)o.Operations;
        bool ds = can(D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE), rt = !ds && can(D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE);
        if (can(0, D3DRTYPE_TEXTURE)) p |= FORMATOP_TEXTURE;
        if (!ds && can(0, D3DRTYPE_VOLUMETEXTURE)) p |= FORMATOP_VOLUMETEXTURE;
        if (!ds && can(0, D3DRTYPE_CUBETEXTURE)) p |= FORMATOP_CUBETEXTURE;
        if (rt) p |= FORMATOP_OFFSCREEN_RENDERTARGET;
        if (rt && (screen || f == 23 || f == 24 || f == 25 || f == 31 || f == 35)) p |= FORMATOP_SAME_FORMAT_RENDERTARGET | FORMATOP_SAME_FORMAT_UP_TO_ALPHA_RENDERTARGET;
        if (ds) p |= FORMATOP_ZSTENCIL | FORMATOP_ZSTENCIL_WITH_ARBITRARY_COLOR_DEPTH;
        if (f == 22) p |= FORMATOP_DISPLAYMODE | FORMATOP_3DACCELERATION;
        if (can(0, D3DRTYPE_SURFACE)) p |= FORMATOP_OFFSCREENPLAIN;
        if (p & FORMATOP_TEXTURE) {
            if (can(D3DUSAGE_QUERY_SRGBREAD, D3DRTYPE_TEXTURE)) p |= FORMATOP_SRGBREAD;
            if (rt && can(D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_SRGBWRITE, D3DRTYPE_TEXTURE)) p |= FORMATOP_SRGBWRITE;
            if (!can(D3DUSAGE_QUERY_FILTER, D3DRTYPE_TEXTURE)) p |= FORMATOP_NOFILTER;
            if (can(D3DUSAGE_QUERY_VERTEXTEXTURE, D3DRTYPE_TEXTURE)) p |= FORMATOP_VERTEXTEXTURE;
            if (!ds && can(D3DUSAGE_AUTOGENMIPMAP, D3DRTYPE_TEXTURE)) p |= FORMATOP_AUTOGENMIPMAP;
            if (f >= 60 && f <= 67) p |= FORMATOP_BUMPMAP;
        }
        if (rt && !can(D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING, D3DRTYPE_SURFACE)) p |= FORMATOP_NOALPHABLEND;
        if (x->CheckDeviceFormatConversion(D3DDEVTYPE_HAL, e, scr) == D3D_OK) p |= FORMATOP_CONVERT_TO_ARGB;
        if (f >= 21 && f <= 25) p |= FORMATOP_MEMBEROFGROUP_ARGB;     // Windows refuses the driver when it is on any other format
        if (!p) continue;
        if (rt || ds) for (UINT n = 2; n <= 8; n *= 2)
            if (x->CheckDeviceMultiSampleType(D3DDEVTYPE_HAL, e, FALSE, D3DMULTISAMPLE_TYPE(n), nullptr) == D3D_OK) { o.BltMsTypes |= 1u << (n - 1) | 1; o.FlipMsTypes |= 1u << (n - 1) | 1; }
        ad->formats.push_back(o);
    }
    INFO("9: %u formats", UINT(ad->formats.size()));
}
static const D3DDDIQUERYTYPE queries[] = { D3DDDIQUERYTYPE_VCACHE, D3DDDIQUERYTYPE_EVENT, D3DDDIQUERYTYPE_OCCLUSION, D3DDDIQUERYTYPE_TIMESTAMP, D3DDDIQUERYTYPE_TIMESTAMPDISJOINT, D3DDDIQUERYTYPE_TIMESTAMPFREQ };
static HRESULT APIENTRY GetCaps(HANDLE ha, const D3DDDIARG_GETCAPS *a)
{
    Adapter *ad = static_cast<Adapter *>(ha);
    FEW(60, "9: caps %u size %u", a->Type, a->DataSize);
    if (!a->pData) return E_INVALIDARG;
    switch (a->Type) {
    case D3DDDICAPS_GETFORMATCOUNT: *static_cast<UINT *>(a->pData) = UINT(ad->formats.size()); return S_OK;
    case D3DDDICAPS_GETFORMATDATA: memcpy(a->pData, ad->formats.data(), std::min<size_t>(a->DataSize, ad->formats.size() * sizeof(FORMATOP))); return S_OK;
    case D3DDDICAPS_GETD3DQUERYCOUNT: *static_cast<UINT *>(a->pData) = std::size(queries); return S_OK;
    case D3DDDICAPS_GETD3DQUERYDATA: memcpy(a->pData, queries, std::min<size_t>(a->DataSize, sizeof(queries))); return S_OK;
    case D3DDDICAPS_GETMULTISAMPLEQUALITYLEVELS: {
        auto *q = static_cast<DDIMULTISAMPLEQUALITYLEVELSDATA *>(a->pData);
        DWORD n = 0;
        if (ad->api->GetAdapter(0)->CheckDeviceMultiSampleType(D3DDEVTYPE_HAL, D3D9Format(q->Format), FALSE, D3DMULTISAMPLE_TYPE(q->MsType), &n) != D3D_OK) n = 0;
        q->QualityLevels = n;
        return S_OK;
    }
    case D3DDDICAPS_GETD3D9CAPS: case D3DDDICAPS_GETD3D8CAPS: {
        D3DCAPS9 c = { };
        ad->api->GetAdapter(0)->GetDeviceCaps(D3DDEVTYPE_HAL, &c);
        c.DevCaps |= 0x02000000 | 0x04000000;        // the driver owns vertex and index buffers; without these Windows keeps them all in ordinary memory and every draw copies its vertices
        c.Caps2 |= D3DCAPS2_CANSHARERESOURCE;
        c.Caps |= 0x1 | 0x40 | 0x200 | 0x04000000;   // DDCAPS 3D, BLT, BLTSTRETCH, BLTCOLORFILL: without BLT Windows takes this for "no hardware", makes no primary and later crashes in full screen
        c.PrimitiveMiscCaps |= 0x2000;              // D3DPMISCCAPS_FOGINFVF, only between driver and Windows: without it Windows refuses a shader model 2 or 3 driver
        if (a->Type == D3DDDICAPS_GETD3D8CAPS) { c.VertexShaderVersion = D3DVS_VERSION(1, 1); c.PixelShaderVersion = D3DPS_VERSION(1, 4); }
        memcpy(a->pData, &c, std::min<size_t>(a->DataSize, sizeof(c)));
        return S_OK;
    }
    default: memset(a->pData, 0, a->DataSize); return S_OK;              // none of it: video, overlays, older interfaces
    }
}
static void drop(Adapter *ad)
{
    ad->api = nullptr;
    if (ad->inst) if (auto f = (PFN_vkDestroyInstance)ad->vk.gipa(ad->inst, "vkDestroyInstance")) f(ad->inst, nullptr);
    delete ad;
}
static HRESULT APIENTRY CloseAdapter(HANDLE ha) { INFO("9: close"); drop(static_cast<Adapter *>(ha)); return S_OK; }
extern "C" __attribute__((visibility("default"))) HRESULT APIENTRY OpenAdapter(D3DDDIARG_OPENADAPTER *a)
{
    INFO("9: open: interface %x version %x", a->Interface, a->Version);
    if (a->Interface != 9) return E_NOTIMPL;
    NX_UMD_INFO i = { };
    D3DDDICB_QUERYADAPTERINFO q = { }; q.pPrivateDriverData = &i; q.PrivateDriverDataSize = sizeof(i);
    HRESULT hr = a->pAdapterCallbacks->pfnQueryAdapterInfoCb(a->hAdapter, &q);
    if (FAILED(hr) || i.magic != NX_UMD_MAGIC) { ERR("9: not our kernel driver: 0x%08lx magic %x", hr, i.magic); return FAILED(hr) ? hr : E_FAIL; }
    Adapter *ad = new Adapter;
    ad->rt = a->hAdapter;
    hr = E_FAIL;
    if (nxvk_open(&ad->vk)) {
        VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO }; app.pApplicationName = "D3D9"; app.pEngineName = "nxd3d"; app.apiVersion = VK_API_VERSION_1_3;
        app.applicationVersion = 1u << UINT(DxvkInstanceFlag::ClientApiIsD3D9);
        VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO }; ci.pApplicationInfo = &app;
        auto make = (PFN_vkCreateInstance)ad->vk.gipa(VK_NULL_HANDLE, "vkCreateInstance");
        if (make && make(&ci, nullptr, &ad->inst) == VK_SUCCESS) {
            try {
                DxvkInstanceImportInfo in = { }; in.loaderProc = ad->vk.gipa; in.instance = ad->inst;
                ad->api = new D3D9InterfaceEx(in);
                if (ad->api->GetAdapter(0)) { listFormats(ad); hr = S_OK; } else ERR("9: no GPU");
            } catch (const DxvkError &e) { ERR("9: %s", e.message().c_str()); }
        } else { ad->inst = VK_NULL_HANDLE; ERR("9: Vulkan does not start"); }
    } else ERR("9: our Vulkan driver does not load: %lu", GetLastError());
    if (FAILED(hr)) { drop(ad); return hr; }
    a->hAdapter = ad; a->DriverVersion = D3D_UMD_INTERFACE_VERSION_WIN7;
    a->pAdapterFuncs->pfnGetCaps = GetCaps; a->pAdapterFuncs->pfnCreateDevice = CreateDevice; a->pAdapterFuncs->pfnCloseAdapter = CloseAdapter;
    return S_OK;
}
