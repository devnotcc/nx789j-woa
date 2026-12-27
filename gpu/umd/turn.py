import sys
def ed(p,L):
    s=open(p).read()
    for a,b in L:
        if (b and b in s) or (not b and a not in s): continue
        assert s.count(a)==1,(p,s.count(a),a[:80]); s=s.replace(a,b)
    open(p,'w').write(s)
ed('resource.h',[('    bool opened;\n','    bool opened;\n    ID3D11Resource *scan;       /* full screen on the turned desktop: the upright picture the panel shows; pResource is the game\'s own */\n    unsigned turn;\n')])
ed('resource.c',[('''    if (resource->base.pResource) {
        ID3D11Resource_Release(resource->base.pResource);
    }

    if (resource->image''','''    if (resource->base.pResource) {
        ID3D11Resource_Release(resource->base.pResource);
    }
    if (resource->scan) ID3D11Resource_Release(resource->scan);

    if (resource->image''')])
ed('dxgi.c',[('''    double p0 = nx_ms();
    hr = virtio_wddm_sync_with_present_context(device, true);''','''    double p0 = nx_ms();
    if (src->scan && FAILED(hr = nx_turn(device, src))) return hr;
    hr = virtio_wddm_sync_with_present_context(device, true);'''),
('void nx_blt_close(VIRTIO_WDDM_Device *device) {','''static HRESULT nx_turn(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *src)
{
    bool side = src->turn != DXGI_DDI_MODE_ROTATION_ROTATE180;
    VIRTIO_WDDM_Resource to = { .base = { .pResource = src->scan, .Width = side ? src->base.Height : src->base.Width, .Height = side ? src->base.Width : src->base.Height } };
    /* the panel stands upright: the picture goes the other way round than the desktop was turned */
    DXGI_DDI_ARG_BLT1 a = { .SrcRight = src->base.Width, .SrcBottom = src->base.Height, .DstRight = to.base.Width, .DstBottom = to.base.Height,
        .Rotate = src->turn == DXGI_DDI_MODE_ROTATION_ROTATE90 ? DXGI_DDI_MODE_ROTATION_ROTATE270 : src->turn == DXGI_DDI_MODE_ROTATION_ROTATE270 ? DXGI_DDI_MODE_ROTATION_ROTATE90 : src->turn };
    return nx_blt(device, (NX_BLT *)device->blt, &to, src, &a);
}
void nx_blt_close(VIRTIO_WDDM_Device *device) {''')])

s=open('dxgi.c').read(); d='static HRESULT nx_turn(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *src);\n'
if d not in s: i=s.index('HRESULT APIENTRY virtio_wddm_present('); open('dxgi.c','w').write(s[:i]+d+s[i:])
ed('thirdparty/dxvk/src/d3d11/d3d11_video.cpp',[('''      uboData.srcRect = srcRect;
      uboData.yMin = 0.0f;
''','''      if (cStreamState.rotationEnabled && cStreamState.rotation != D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY) {
        // nx: clockwise, x and y of the source by u and v of the target
        static const float turns[3][6] = { { 0, -1, 1, 0, 0, 1 }, { -1, 0, 0, -1, 1, 1 }, { 0, 1, -1, 0, 1, 0 } };
        const float *t = turns[(uint32_t(cStreamState.rotation) - 1) % 3];
        float sx = uboData.coordMatrix[0][0], sy = uboData.coordMatrix[1][1];
        for (uint32_t i = 0; i < 3; i++) {
          uboData.coordMatrix[i][0] = t[2 * i] * sx + (i == 2 ? uboData.coordMatrix[2][0] : 0.0f);
          uboData.coordMatrix[i][1] = t[2 * i + 1] * sy + (i == 2 ? uboData.coordMatrix[2][1] : 0.0f);
        }
      }
      uboData.srcRect = srcRect;
      uboData.yMin = 0.0f;
'''),('''    if (Enable && Rotation != D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY)
      Logger::err(str::format("D3D11VideoContext: Unsupported rotation: ", Rotation));
''','')])
# drawing waits until its picture has left the panel (NX_OFF)
ed('resource.h',[('    unsigned turn;\n','    unsigned turn;\n    uint64_t shown;             /* name of the memory the panel shows, 0: not a screen picture */\n')])
ed('shared.inc',[('    if (primary) {\n        tag.source','    if (primary) {\n        res->shown = tag.name;\n        tag.source')])
ed('thirdparty/dxvk/src/d3d11/d3d11_context_imm.h',[('    ~D3D11ImmediateContext();\n','    ~D3D11ImmediateContext();\n\n    void NxCall(void (*fn)(void *), void *arg);\n')])
ed('thirdparty/dxvk/src/d3d11/d3d11_context_imm.cpp',[('extern "C" int nx_flush_waits(void);\nnamespace dxvk {\n','''extern "C" int nx_flush_waits(void);
// Calls fn on the thread that turns Direct3D commands into GPU work, between what is recorded before and after
extern "C" void nx_cs_call(ID3D11DeviceContext *ctx, void (*fn)(void *), void *arg) {
  static_cast<dxvk::D3D11ImmediateContext *>(ctx)->NxCall(fn, arg);
}
namespace dxvk {
  void D3D11ImmediateContext::NxCall(void (*fn)(void *), void *arg) {
    D3D10DeviceLock lock = LockContext();
    EmitCs([fn, arg] (DxvkContext *ctx) { fn(arg); });
    FlushCsChunk();
  }
''')])
ed('dxgi.c',[('''static HRESULT nx_turn(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *src);
''','''static HRESULT nx_turn(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *src);
void nx_cs_call(ID3D11DeviceContext *ctx, void (*fn)(void *), void *arg);
static void nx_off_wait(void *event) { WaitForSingleObject(event, 60); CloseHandle(event); }
/* The picture is about to be drawn on: is it still on the panel, or on its way there? Then the GPU work that follows waits,
 * the program itself goes on. */
static void nx_off(VIRTIO_WDDM_Device *device, uint64_t name)
{
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    NX_OFF o = { .magic = NX_OFF_MAGIC, .name = name, .event = (uintptr_t)ev };
    D3DDDICB_ESCAPE e = { .hDevice = device->base.hRTDevice.handle, .pPrivateDriverData = &o, .PrivateDriverDataSize = sizeof(o) };
    HRESULT hr = device->base.KTCallbacks.pfnEscapeCb(device->base.pAdapter->hRTAdapter.handle, &e);
    static int n; if (FAILED(hr) && n++ < 5) ERROR("is the picture off the screen: 0x%08lx", hr);
    bool busy = SUCCEEDED(hr) && o.busy;
    if (busy && ev) nx_cs_call((ID3D11DeviceContext *)device->base.pCtx1, nx_off_wait, ev); else if (ev) CloseHandle(ev);
}
'''),
('    if (src->scan && FAILED(hr = nx_turn(device, src))) return hr;\n','''    if (src->scan) {
        nx_off(device, src->shown);
        if (FAILED(hr = nx_turn(device, src))) return hr;
    }
'''),
('    device->base.pUMCallbacks->pfnStateOmRenderTargetsCb(device->base.hRTCoreLayer);\n\n    return S_OK;\n','''    device->base.pUMCallbacks->pfnStateOmRenderTargetsCb(device->base.hRTCoreLayer);

    /* Windows lists the visible picture first. What the program draws next is behind the handle it has just presented. */
    for (size_t i = 0; i < pArgs->Resources; i++) {
        VIRTIO_WDDM_Resource *back = (void *) pArgs->pResources[i];
        if (back == device->present.last && back->shown && !back->scan) nx_off(device, back->shown);
    }
    return S_OK;
''')])
ed('device.h',[('        HANDLE context;\n','        HANDLE context;\n        void *last;             /* the surface presented last */\n')])
ed('dxgi.c',[('    double p0 = nx_ms();\n    if (src->scan) {','    double p0 = nx_ms();\n    device->present.last = src;\n    if (src->scan) {')])
