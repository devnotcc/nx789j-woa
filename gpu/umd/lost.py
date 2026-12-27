# A program whose GPU job hung or faulted has lost the device: tell Windows, so that it makes a new one, and hand over no more
# pictures (each would keep Windows' queue waiting 2 s for a GPU signal that never comes, for every program). Run in ~/wintc/nxd3d.
T='thirdparty/triton/src/virtio/neptune/triton/'
def one(f,*rs):
    t=open(f).read()
    for a,b in rs:
        if b in t: continue
        assert t.count(a)==1,(f,a,t.count(a)); t=t.replace(a,b)
    open(f,'w').write(t)
one(T+'triton.h',('#define tritonSetError(pD, hr) tritonSetError_impl(pD, hr, __FUNCTION__)\n','''#define tritonSetError(pD, hr) tritonSetError_impl(pD, hr, __FUNCTION__)
#ifndef D3DDDIERR_DEVICEREMOVED
#define D3DDDIERR_DEVICEREMOVED ((HRESULT)0x88760870L)
#endif
BOOL tritonLost(PTRITON_DEVICE pD);     /* the device is gone; Windows has been told */
'''))
one(T+'tritonDDI.c',('void tritonSetError_impl(PTRITON_DEVICE pD, HRESULT hr, const char *function)\n{\n','''BOOL tritonLost(PTRITON_DEVICE pD)
{
    if (!pD || !pD->pDev1 || SUCCEEDED(ID3D11Device1_GetDeviceRemovedReason(pD->pDev1))) return FALSE;
    if (pD->pUMCallbacks && pD->pUMCallbacks->pfnSetErrorCb) pD->pUMCallbacks->pfnSetErrorCb(pD->hRTCoreLayer, D3DDDIERR_DEVICEREMOVED);
    return TRUE;
}

void tritonSetError_impl(PTRITON_DEVICE pD, HRESULT hr, const char *function)
{
    if (hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG) hr = D3DDDIERR_DEVICEREMOVED;
'''))
one(T+'tritonView.c',('    if (!pD || !pD->pCtx1) return;\n    ID3D11DeviceContext1_Flush(pD->pCtx1);\n','    if (!pD || !pD->pCtx1 || tritonLost(pD)) return;\n    ID3D11DeviceContext1_Flush(pD->pCtx1);\n'),
  ('    if (!pD || !pD->pCtx1) return FALSE;\n    ID3D11DeviceContext1_Flush(pD->pCtx1);\n','    if (!pD || !pD->pCtx1 || tritonLost(pD)) return FALSE;\n    ID3D11DeviceContext1_Flush(pD->pCtx1);\n'),
  ('    if (!pD) return FALSE;\n    if (pD->pCtx3) {\n        ID3D11DeviceContext3_Flush1','    if (!pD || tritonLost(pD)) return FALSE;\n    if (pD->pCtx3) {\n        ID3D11DeviceContext3_Flush1'))
one(T+'tritonResource.c',('    if (!pD || !r || !r->pResource || !pMapped) return;\n\n    UINT mapFlags = 0;\n','''    if (!pD || !r || !r->pResource || !pMapped) return;
    if (tritonLost(pD)) { pMapped->pData = NULL; pMapped->RowPitch = pMapped->DepthPitch = 0; return; }

    UINT mapFlags = 0;
'''))
one(T+'tritonQuery.c',('    if (!pD || !q || !q->pQuery) return;\n    /* DDI\'s D3D10_DDI_GET_DATA_FLAG','    if (!pD || !q || !q->pQuery || tritonLost(pD)) return;\n    /* DDI\'s D3D10_DDI_GET_DATA_FLAG'))
one('dxgi.c',('    double p0 = nx_ms();\n    device->present.last = src;\n','    if (tritonLost(&device->base)) return D3DDDIERR_DEVICEREMOVED;\n    double p0 = nx_ms();\n    device->present.last = src;\n'),
  ('    VIRTIO_WDDM_Resource *src = (void *) pArgs->hSrcResource;\n\n    if (pArgs->Flags.Resolve) {\n        ID3D11DeviceContext1_Resolve','    VIRTIO_WDDM_Resource *src = (void *) pArgs->hSrcResource;\n\n    if (tritonLost(&device->base)) return D3DDDIERR_DEVICEREMOVED;\n    if (pArgs->Flags.Resolve) {\n        ID3D11DeviceContext1_Resolve'))
print('lost.py done')
