# telloff.py <nxd3d dir>: a presented picture is drawn on again only when Windows' queue has copied it (or, handed over, given it back).
import sys,os,shutil
R=sys.argv[1]; B=os.path.join(R,'..','pretell'); os.makedirs(B,exist_ok=True)
def ed(f,L):
    p=os.path.join(R,f); s=open(p,encoding='utf-8',newline='').read()
    if 'nx_tell' in s or 'HANDLE ticket' in s or 'nx9_tell' in s or 'NX_TELL' in s: print(f,'already done'); return
    shutil.copy(p,os.path.join(B,f)); crlf='\r\n' in s; s=s.replace('\r\n','\n')
    for a,b in L:
        assert s.count(a)==1,(f,s.count(a),a); s=s.replace(a,b)
    open(p,'w',encoding='utf-8',newline='').write(s.replace('\n','\r\n') if crlf else s); print(f,'ok')
TAG=[("typedef struct { unsigned magic, zero; unsigned long long event; } NX_WAIT;\n","""typedef struct { unsigned magic, zero; unsigned long long event; } NX_WAIT;
// The same the other way round: the queue sets the event when it gets there. Sent with a picture in the allocation list as "written to":
// Windows lets that through only when nobody shows or composes the picture any more.
#define NX_TELL_MAGIC    0x4C54584Eu        // 'NXTL'
""")]
ed('nxtag.h',TAG)
if len(sys.argv)>2: sys.exit()
ed('device.h',[("        unsigned fit;           /* NX_FIT_* */\n","        unsigned fit;           /* NX_FIT_* */\n        bool flip;              /* the last present handed the picture itself over, no copy */\n        bool turns;             /* the program's pictures take turns */\n")])
ed('dxgi.c',[
("static void nx_resident(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *res)\n{\n    TRITON_DEVICE *b = &device->base;\n    HRESULT hr;\n    res->resident = true;\n",
 "static bool nx_resident(VIRTIO_WDDM_Device *device, const D3DKMT_HANDLE *alloc)\n{\n    TRITON_DEVICE *b = &device->base;\n    HRESULT hr;\n"),
("    if (!b->hPagingQueue || !b->KTCallbacks.pfnMakeResidentCb) return;\n","    if (!b->hPagingQueue || !b->KTCallbacks.pfnMakeResidentCb) return true;\n"),
(".AllocationList = &res->base.hKMAllocation,",".AllocationList = alloc,"),
("    else if (FAILED(hr)) { static int n; res->resident = false; if (n++ < 5) ERROR(\"make resident: 0x%08lx\", hr); }\n}\n",
"""    else if (FAILED(hr)) { static int n; if (n++ < 5) ERROR("make resident: 0x%08lx", hr); return false; }
    return true;
}
/* A present "by copy" is done when its turn comes in Windows' queue, and a picture handed over to the compositor comes back only when that
 * has taken a newer one. Our drawing goes past Windows' queue, so nothing holds it back: a picture that is being drawn again gets copied
 * (CS:GO: only sky in every third one). So every present gets a ticket: an event the queue sets when it is past it. The GPU work that
 * draws on the same picture again waits for that. With alloc: only when Windows allows writing to it. */
static void nx_tell_wait(void *event)
{
    static double sum, most; static unsigned n, late;
    double a = nx_ms(), t;
    if (WaitForSingleObject(event, 250) != WAIT_OBJECT_0) late++;
    CloseHandle(event);
    t = nx_ms() - a; sum += t; if (t > most) most = t;
    if (++n < 500) return;
    INFO("500 pictures back from Windows: waited %.2f ms each, longest %.0f ms, given up %u", sum / n, most, late);
    sum = most = 0; n = late = 0;
}
static HANDLE nx_tell(VIRTIO_WDDM_Device *device, D3DKMT_HANDLE alloc, bool *resident)
{
    static unsigned calls; static bool off;                     /* for comparisons while a program runs */
    if (!(calls++ & 63)) off = GetFileAttributesA("C:/ProgramData/nxd3d/notell.on") != INVALID_FILE_ATTRIBUTES;
    if (off || !device->present.cmd || device->present.cmd_size < sizeof(NX_WAIT) || (alloc && (!device->present.al || !device->present.al_size))) return NULL;
    if (alloc && !*resident && !(*resident = nx_resident(device, &alloc))) return NULL;
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!ev) return NULL;
    *(NX_WAIT *)device->present.cmd = (NX_WAIT) { .magic = NX_TELL_MAGIC, .event = (uintptr_t)ev };
    if (alloc) device->present.al[0] = (D3DDDI_ALLOCATIONLIST) { .hAllocation = alloc, .WriteOperation = 1 };
    D3DDDICB_RENDER r = { .CommandLength = sizeof(NX_WAIT), .NumAllocations = alloc ? 1 : 0, .hContext = device->present.context };
    HRESULT hr = device->base.KTCallbacks.pfnRenderCb(device->base.hRTDevice.handle, &r);
    if (r.pNewCommandBuffer) { device->present.cmd = r.pNewCommandBuffer; device->present.cmd_size = r.NewCommandBufferSize; }
    if (r.pNewAllocationList) { device->present.al = r.pNewAllocationList; device->present.al_size = r.NewAllocationListSize; }
    if (FAILED(hr)) { static int n; if (n++ < 5) ERROR("ask for a picture back: 0x%08lx", hr); CloseHandle(ev); return NULL; }
    return ev;
}
"""),
("    if (pArgs->Flags.Blt && !src->resident) nx_resident(device, src);\n","    if (pArgs->Flags.Blt && !src->resident) src->resident = nx_resident(device, &src->base.hKMAllocation);\n    device->present.flip = !pArgs->Flags.Blt;\n"),
("    /* Windows lists the visible picture first. What","    device->present.turns = true;\n    /* Windows lists the visible picture first. What"),
("        ERROR(\"%s: Failed to present: 0x%08lx\", __FUNCTION__, hr);\n        return hr;\n    }\n","""        ERROR("%s: Failed to present: 0x%08lx", __FUNCTION__, hr);
        return hr;
    }
    if (pArgs->Flags.Blt) {
        if (src->ticket) { nx_cs_call((ID3D11DeviceContext *)device->base.pCtx1, nx_tell_wait, src->ticket); src->ticket = NULL; }
        HANDLE ev = nx_tell(device, 0, NULL);
        if (ev && device->present.turns) src->ticket = ev;                          /* drawn on again only when its turn comes: see below */
        else if (ev) nx_cs_call((ID3D11DeviceContext *)device->base.pCtx1, nx_tell_wait, ev);
    }
"""),
("        if (back == device->present.last && back->shown && !back->scan) nx_off(device, back->shown);\n",
"""        if (back != device->present.last || back->scan) continue;
        if (back->shown) nx_off(device, back->shown);
        else {
            HANDLE ev = back->ticket;
            back->ticket = NULL;
            if (!ev && device->present.flip) ev = nx_tell(device, back->base.hKMAllocation, &back->resident);
            if (ev) nx_cs_call((ID3D11DeviceContext *)device->base.pCtx1, nx_tell_wait, ev);
        }
"""),
])
ed('resource.h',[("    bool resident;              /* asked Windows to keep the allocation in memory */\n","    bool resident;              /* asked Windows to keep the allocation in memory */\n    HANDLE ticket;              /* nx_tell of its last present by copy, or NULL */\n")])
ed('resource.c',[("void APIENTRY virtio_wddm_destroy_resource(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hResource) {\n","void APIENTRY virtio_wddm_destroy_resource(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hResource) {\n    if (((VIRTIO_WDDM_Resource *)hResource.pDrvPrivate)->ticket) CloseHandle(((VIRTIO_WDDM_Resource *)hResource.pDrvPrivate)->ticket);   /* nx_tell of dxgi.c */\n")])
ed('nine.h',[("int nx9_wait_in_kernel(void *dev, HANDLE event);\n","int nx9_wait_in_kernel(void *dev, HANDLE event);\nHANDLE nx9_tell(void *dev, unsigned alloc, int *resident);     // the same for a picture Windows' compositor has\nvoid nx9_tell_wait(HANDLE event);\n")])
ed('nine_dxgi.inc',[("HANDLE nx9_off(void *dev, uint64_t name, unsigned *fit)\n","""HANDLE nx9_tell(void *dev, unsigned alloc, int *resident) { bool r = *resident != 0; HANDLE ev = nx_tell(dev, alloc, &r); *resident = r; return ev; }
void nx9_tell_wait(HANDLE event) { nx_tell_wait(event); }
HANDLE nx9_off(void *dev, uint64_t name, unsigned *fit)
""")])
ed('nine.cpp',[
("static HRESULT primary(NxNine *d, Res *r,","""namespace dxvk { static Com<D3D9Surface> makeOwn(NxNine *d, D3D9_COMMON_TEXTURE_DESC *c) { return ::makeSurface(d, c, 0); }
static Com<IDirect3DBaseTexture9> makeOwnTex(NxNine *d, D3D9CommonTexture *like)
{
    D3D9_COMMON_TEXTURE_DESC c = *like->Desc();
    Com<IDirect3DBaseTexture9> t = new D3D9Texture2D(d->dev.ptr(), &c, false, nullptr);
    d->dev->IncrementLosableCounter();
    d->fresh()->InitTexture(GetCommonTexture(t.ptr()));
    GetCommonTexture(t.ptr())->ClearDirtyBoxes();
    return t;
} }
static HRESULT primary(NxNine *d, Res *r,"""),
("struct NxNine {\n    Adapter *ad;","struct NxNine;\nstatic Com<D3D9Surface> makeOwn(NxNine *d, D3D9_COMMON_TEXTURE_DESC *c);\nstatic Com<IDirect3DBaseTexture9> makeOwnTex(NxNine *d, D3D9CommonTexture *like);\n\nstruct NxNine {\n    Adapter *ad;"),
("    UINT turn = 0;\n    std::vector<NX9_PIC> win;","    UINT turn = 0;\n    bool away = false; int resident = 0;            // a single picture handed to Windows, not asked back yet\n    HANDLE ticket = nullptr;                        // set when Windows' queue has copied it\n    HANDLE winTicket[3] = { };\n    Com<IDirect3DSurface9> out;                     // the shared picture itself; tex or plain[0] is then a private one the program draws on\n    ~Res() { if (ticket) CloseHandle(ticket); for (HANDLE t : winTicket) if (t) CloseHandle(t); }\n    std::vector<NX9_PIC> win;"),
("    // Hands everything over; Windows' queue goes on with the present when the GPU has finished it\n",
"""    Res *rt0 = nullptr;                             // bound as the first target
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
"""),
("    NxNine *d = D(h);\n    Com<IDirect3DSurface9> s = a->hRenderTarget ?","    NxNine *d = D(h);\n    if (a->RenderTargetIndex == 0) d->rt0 = R(a->hRenderTarget);\n    if (a->hRenderTarget) d->back(R(a->hRenderTarget), true);\n    Com<IDirect3DSurface9> s = a->hRenderTarget ?"),
("    bool ts = !t->sys.empty(), ss = !s->sys.empty();\n    HRESULT hr = S_OK;\n","    bool ts = !t->sys.empty(), ss = !s->sys.empty();\n    HRESULT hr = S_OK;\n    d->back(t);\n"),
("    Com<IDirect3DSurface9> s = t->sys.empty() ? t->surf(a->SubResourceIndex) : nullptr;\n    if (s == nullptr) { FEW(3, \"9: ColorFill","    d->back(t);\n    Com<IDirect3DSurface9> s = t->sys.empty() ? t->surf(a->SubResourceIndex) : nullptr;\n    if (s == nullptr) { FEW(3, \"9: ColorFill"),
("    from = s->win[s->winAt].alloc;\n","    d->hold(s->winTicket[s->winAt]);\n    from = s->win[s->winAt].alloc;\n"),
("    D3DKMT_HANDLE from = s && i < s->pic.size() ?","""    if (s && s->out != nullptr) {
        if (FAILED(hr = d->dev->StretchRect(s->surf(0).ptr(), nullptr, s->out.ptr(), nullptr, D3DTEXF_NONE))) FEW(5, "9: copy to the shared picture: 0x%08lx", hr);
    }
    D3DKMT_HANDLE from = s && i < s->pic.size() ?"""),
("    // Two pictures ahead of the GPU at most:","""    // One shared picture of several (full screen composed by Windows): the compositor reads it itself, although Windows calls it a copy
    if (s && s->f.SharedResource && s->scan.empty() && s->pic.size() == 1 && SUCCEEDED(hr)) s->away = true;
    else if (a->Flags.Blt && s && SUCCEEDED(hr)) {
        if (!s->pic.empty()) d->back(s);            // presented twice without being drawn on
        int none = 0; HANDLE ev = nx9_tell(d->k, 0, &none);
        if (s->pic.empty()) { if (ev) { if (s->winTicket[s->winAt]) CloseHandle(s->winTicket[s->winAt]); s->winTicket[s->winAt] = ev; } }
        else { s->ticket = ev; if (s == d->rt0) d->back(s); }
    }
    // Two pictures ahead of the GPU at most:"""),
])
