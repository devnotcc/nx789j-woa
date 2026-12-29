# In WSL: driver model 2.x: a picture Windows copies itself (old swap chains in a window) must be asked to stay in memory, or the program loses the device.
import os
R=os.path.expanduser('~/wintc/nxd3d/')
def ed(f,a,b):
    s=open(R+f).read()
    if b in s: print('already',f); return
    assert s.count(a)==1,(f,s.count(a)); open(R+f,'w').write(s.replace(a,b)); print('changed',f)
ed('resource.h','    uint64_t shown; ','    bool resident;              /* asked Windows to keep the allocation in memory */\n    uint64_t shown; ')
ed('dxgi.c','HRESULT APIENTRY virtio_wddm_present(DXGI_DDI_ARG_PRESENT *pArgs) {','''/* Windows' own copy of a picture into a window (swap effects "discard" and "sequential") reads this allocation. Since driver model 2.0
 * it does so only after MakeResident; without: "Allocation is not requested to be resident" and the device is gone. Model 1.3 has no such thing. */
static void nx_resident(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *res)
{
    TRITON_DEVICE *b = &device->base;
    HRESULT hr;
    res->resident = true;
    if (!b->PagingQueueTried) {
        D3DDDICB_CREATEPAGINGQUEUE q = { .Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL };
        b->PagingQueueTried = TRUE;
        hr = b->KTCallbacks.pfnCreatePagingQueueCb ? b->KTCallbacks.pfnCreatePagingQueueCb(b->hRTDevice.handle, &q) : E_NOTIMPL;
        if (SUCCEEDED(hr)) { b->hPagingQueue = q.hPagingQueue; b->PagingFenceVa = q.FenceValueCPUVirtualAddress; }
        INFO("paging queue: 0x%08lx", hr);
    }
    if (!b->hPagingQueue || !b->KTCallbacks.pfnMakeResidentCb) return;
    D3DDDI_MAKERESIDENT m = { .hPagingQueue = b->hPagingQueue, .NumAllocations = 1, .AllocationList = &res->base.hKMAllocation, .Flags.CantTrimFurther = 1 };
    hr = b->KTCallbacks.pfnMakeResidentCb(b->hRTDevice.handle, &m);
    if (hr == E_PENDING && b->PagingFenceVa) for (int i = 0; i < 1000 && *b->PagingFenceVa < m.PagingFenceValue; i++) Sleep(i < 20 ? 0 : 1);
    else if (FAILED(hr)) { static int n; res->resident = false; if (n++ < 5) ERROR("make resident: 0x%08lx", hr); }
}
HRESULT APIENTRY virtio_wddm_present(DXGI_DDI_ARG_PRESENT *pArgs) {''')
ed('dxgi.c','    DXGIDDICB_PRESENT present = {\n        .hSrcAllocation','    if (pArgs->Flags.Blt && !src->resident) nx_resident(device, src);\n\n    DXGIDDICB_PRESENT present = {\n        .hSrcAllocation')
