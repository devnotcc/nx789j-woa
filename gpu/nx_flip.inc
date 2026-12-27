/* SPDX-License-Identifier: MIT
 * Vulkan and OpenGL windows as real flips (nxgpu). Windows shows pictures without a copy, with vsync and full screen only when they
 * come through a Direct3D swap chain. So every window gets one: the finished picture (a linear buffer in GPU memory) is opened by our
 * own Direct3D part through its name, the GPU copies it into the swap chain and Windows flips. Falls back to GDI when that fails.
 * NX_VK_FLIP=0 in the environment: always GDI. */
#include <d3d11.h>
#include <d3d10.h>
#include <dxgi1_5.h>
extern "C" uint64_t nx_memory_name(VkDeviceMemory mem);

struct nx_flip { HWND wnd; int refs; IDXGISwapChain3 *sc; HANDLE wait; UINT w, h; DXGI_FORMAT fmt; struct nx_flip *next; };
static struct {
   SRWLOCK lock; int state; bool tear;                 /* state: 0 not tried, 1 works, 2 off */
   ID3D11Device *dev; ID3D11DeviceContext *ctx; IDXGIFactory5 *fac;
   void (*next_texture)(uint64_t name, uint64_t offset, uint32_t pitch);
   struct nx_flip *list;
} nxf = { SRWLOCK_INIT };
static const GUID nx_iid_dev1 = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };   /* IDXGIFactory1 */
static const GUID nx_iid_fac5 = { 0x7632e1f5, 0xee65, 0x4dca, { 0x87, 0xfd, 0x84, 0xcd, 0x75, 0xf8, 0x83, 0x8d } };
static const GUID nx_iid_sc3 = { 0x94d99bdb, 0xf1f8, 0x4ab0, { 0xb2, 0x36, 0x7d, 0xa0, 0x17, 0x0e, 0xda, 0xb1 } };
static const GUID nx_iid_tex = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static const GUID nx_iid_mt = { 0x9b7e4e00, 0x342c, 0x4106, { 0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0 } };

static void nx_flip_say(const char *what, HRESULT r)
{
   static int on = -1;
   if (on < 0) { char v[4] = ""; GetEnvironmentVariableA("NX_VK_FLIP", v, sizeof(v)); on = v[0] == '2'; }        /* 2: tell on stderr */
   if (on) { fprintf(stderr, "nx_flip: %s 0x%08lx\n", what, (unsigned long)r); fflush(stderr); }
}
static bool nx_flip_ready(void)
{
   AcquireSRWLockExclusive(&nxf.lock);
   if (!nxf.state) {
      wchar_t p[MAX_PATH]; char off[4] = "";
      nxf.state = 2;
      GetEnvironmentVariableA("NX_VK_FLIP", off, sizeof(off));
      UINT n = off[0] == '0' ? 0 : GetSystemDirectoryW(p, MAX_PATH - 12);
      if (n) {
         wcscpy(p + n, L"\\d3d11.dll");             /* the full path: a game may have a Direct3D of its own beside it */
         HMODULE d = LoadLibraryExW(p, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
         PFN_D3D11_CREATE_DEVICE create = d ? (PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(d, "D3D11CreateDevice") : NULL;
         const D3D_FEATURE_LEVEL want[] = { D3D_FEATURE_LEVEL_11_0 };
         /* Direct3D 12 programs carry a dxgi.dll of their own (DXVK's). Windows' d3d11.dll would ask that one for the graphics card and
          * crash, so the card comes from Windows' dxgi.dll here. */
         IDXGIAdapter1 *card = NULL; IDXGIFactory1 *own = NULL;
         wcscpy(p + n, L"\\dxgi.dll");
         HMODULE x = LoadLibraryExW(p, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
         HRESULT (WINAPI *make)(REFIID, void **) = x ? (HRESULT (WINAPI *)(REFIID, void **))(void *)GetProcAddress(x, "CreateDXGIFactory1") : NULL;
         if (make && SUCCEEDED(make(nx_iid_dev1, (void **)&own))) { if (FAILED(own->EnumAdapters1(0, &card))) card = NULL; own->Release(); }
         if (create && card && SUCCEEDED(create(card, D3D_DRIVER_TYPE_UNKNOWN, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, want, 1, D3D11_SDK_VERSION, &nxf.dev, NULL, &nxf.ctx))) {
#ifdef __i386__
            HMODULE u = GetModuleHandleW(L"nxd3d32.dll");
#else
            HMODULE u = GetModuleHandleW(L"nxd3d.dll");
#endif
            IDXGIDevice *xd = NULL; IDXGIAdapter *ad = NULL; ID3D10Multithread *mt = NULL; BOOL tear = FALSE;
            nxf.next_texture = u ? (void (*)(uint64_t, uint64_t, uint32_t))(void *)GetProcAddress(u, "nx_next_texture") : NULL;
            if (nxf.next_texture && SUCCEEDED(nxf.dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&xd)) && SUCCEEDED(xd->GetAdapter(&ad)) &&
                SUCCEEDED(ad->GetParent(nx_iid_fac5, (void **)&nxf.fac)) && SUCCEEDED(nxf.ctx->QueryInterface(nx_iid_mt, (void **)&mt))) {
               mt->SetMultithreadProtected(TRUE);
               nxf.tear = SUCCEEDED(nxf.fac->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof(tear))) && tear;
               nxf.state = 1;
            }
            if (mt) mt->Release();
            if (ad) ad->Release();
            if (xd) xd->Release();
         }
         if (card) card->Release();
      }
   }
   bool ok = nxf.state == 1;
   ReleaseSRWLockExclusive(&nxf.lock);
   return ok;
}

static UINT nx_flip_flags(void) { return DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (nxf.tear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0); }

/* One Direct3D swap chain per window; a new Vulkan swap chain of the same window takes it over. */
static struct nx_flip *nx_flip_get(HWND wnd, UINT w, UINT h, VkFormat vf)
{
   DXGI_FORMAT fmt = vf == VK_FORMAT_R8G8B8A8_UNORM || vf == VK_FORMAT_R8G8B8A8_SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
   if (!nx_flip_ready()) return NULL;
   AcquireSRWLockExclusive(&nxf.lock);
   struct nx_flip *f = nxf.list;
   while (f && f->wnd != wnd) f = f->next;
   if (f && (f->w != w || f->h != h || f->fmt != fmt)) {
      nxf.ctx->ClearState(); nxf.ctx->Flush();
      HRESULT r = f->sc->ResizeBuffers(3, w, h, fmt, nx_flip_flags());
      nx_flip_say("new size", r);
      if (FAILED(r)) { ReleaseSRWLockExclusive(&nxf.lock); return NULL; }
      f->w = w; f->h = h; f->fmt = fmt;
   }
   if (!f) {
      IDXGISwapChain1 *s1 = NULL; IDXGISwapChain3 *s3 = NULL;
      DXGI_SWAP_CHAIN_DESC1 d = {};
      d.Width = w; d.Height = h; d.Format = fmt; d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 3;
      d.Scaling = DXGI_SCALING_STRETCH; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.AlphaMode = DXGI_ALPHA_MODE_IGNORE; d.Flags = nx_flip_flags();
      HRESULT r = nxf.fac->CreateSwapChainForHwnd(nxf.dev, wnd, &d, NULL, NULL, &s1);
      nx_flip_say("new swap chain", r);
      if (SUCCEEDED(r) && SUCCEEDED(s1->QueryInterface(nx_iid_sc3, (void **)&s3))) {
         nxf.fac->MakeWindowAssociation(wnd, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
         char v[4] = ""; GetEnvironmentVariableA("NX_VK_LATENCY", v, sizeof(v));
         s3->SetMaximumFrameLatency(v[0] >= '1' && v[0] <= '9' ? v[0] - '0' : 3);
         f = (struct nx_flip *)calloc(1, sizeof(*f));
         if (f) { f->wnd = wnd; f->sc = s3; f->wait = s3->GetFrameLatencyWaitableObject(); f->w = w; f->h = h; f->fmt = fmt; f->next = nxf.list; nxf.list = f; }
         else s3->Release();
      }
      if (s1) s1->Release();
   }
   if (f) f->refs++;
   ReleaseSRWLockExclusive(&nxf.lock);
   return f;
}
static void nx_flip_put(struct nx_flip *f)             /* the Direct3D swap chain stays with the window for the next Vulkan one */
{
   if (!f) return;
   AcquireSRWLockExclusive(&nxf.lock);
   f->refs--;
   ReleaseSRWLockExclusive(&nxf.lock);
}
static void nx_flip_forget(HWND wnd)                   /* the window's Vulkan surface goes; also what is left of closed windows */
{
   AcquireSRWLockExclusive(&nxf.lock);
   for (struct nx_flip **p = &nxf.list; *p;) {
      struct nx_flip *f = *p;
      if (f->refs > 0 || (f->wnd != wnd && IsWindow(f->wnd))) { p = &f->next; continue; }
      *p = f->next;
      if (f->wait) CloseHandle(f->wait);
      f->sc->Release();
      nxf.ctx->ClearState(); nxf.ctx->Flush();        /* or the window's next swap chain would be refused */
      free(f);
      nx_flip_say("swap chain gone", 0);
   }
   ReleaseSRWLockExclusive(&nxf.lock);
}

struct nx_flip_image { ID3D11Texture2D *tex; ID3D11Query *done; };
static bool nx_flip_image_init(struct nx_flip *f, struct nx_flip_image *i, VkDeviceMemory mem, uint32_t pitch)
{
   D3D11_TEXTURE2D_DESC d = {}; D3D11_QUERY_DESC q = { D3D11_QUERY_EVENT, 0 };
   uint64_t name = nx_memory_name(mem);
   if (!name) return false;
   d.Width = f->w; d.Height = f->h; d.MipLevels = d.ArraySize = 1; d.Format = f->fmt; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   nxf.next_texture(name, 0, pitch);
   HRESULT r = nxf.dev->CreateTexture2D(&d, NULL, &i->tex);
   nxf.next_texture(0, 0, 0);
   return SUCCEEDED(r) && SUCCEEDED(nxf.dev->CreateQuery(&q, &i->done));
}
static bool nx_flip_done(struct nx_flip_image *i) { return nxf.ctx->GetData(i->done, NULL, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_FALSE; }
static void nx_nap(void)                               /* half a millisecond */
{
   static __thread HANDLE t;
   LARGE_INTEGER due; due.QuadPart = -5000;
   if (!t) t = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
   if (t && SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(t, 20); else Sleep(1);
}
static double nx_ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
static double nx_acq_ms;
static void nx_flip_times(double a, double b, double c, double d)
{
   static double s[4], last; static int n;
   s[0] += b - a; s[1] += c - b; s[2] += d - c; if (last) s[3] += a - last; last = d;
   if (++n < 200) return;
   char t[160]; snprintf(t, sizeof(t), "200 pictures: queue %.2f, copy %.2f, present %.2f, program %.2f of which waiting for a picture %.2f ms each", s[0] / n, s[1] / n, s[2] / n, s[3] / n, nx_acq_ms / n);
   nx_flip_say(t, 0); s[0] = s[1] = s[2] = s[3] = nx_acq_ms = 0; n = 0;
}
static HRESULT nx_flip_present(struct nx_flip *f, struct nx_flip_image *i, VkPresentModeKHR mode)
{
   bool fifo = mode == VK_PRESENT_MODE_FIFO_KHR || mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR;
   ID3D11Texture2D *b = NULL;
   double t0 = nx_ms();
   WaitForSingleObject(f->wait, fifo ? 1000 : 0);
   double t1 = nx_ms();
   AcquireSRWLockExclusive(&nxf.lock);
   HRESULT r = f->sc->GetBuffer(0, nx_iid_tex, (void **)&b);
   if (SUCCEEDED(r)) {
      nxf.ctx->CopyResource(b, i->tex);
      nxf.ctx->End(i->done);
      b->Release();
   }
   ReleaseSRWLockExclusive(&nxf.lock);
   double t2 = nx_ms();
   if (SUCCEEDED(r)) r = f->sc->Present(fifo ? 1 : 0, mode == VK_PRESENT_MODE_IMMEDIATE_KHR && nxf.tear ? DXGI_PRESENT_ALLOW_TEARING : 0);
   nx_flip_times(t0, t1, t2, nx_ms());
   if (r == DXGI_STATUS_OCCLUDED && fifo) Sleep(8);
   return r;
}
