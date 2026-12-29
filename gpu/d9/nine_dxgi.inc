// SPDX-License-Identifier: AGPL-3.0-or-later (part of nxd3d)
// at the end of dxgi.c
#include "nine.h"
int nx9_wait_in_kernel(void *dev, HANDLE event) { if (!nx_wait_in_kernel(dev, event)) return 0; nx_keep_event(event); return 1; }
HANDLE nx9_tell(void *dev, unsigned alloc, int *resident) { bool r = *resident != 0; HANDLE ev = nx_tell(dev, alloc, &r); *resident = r; return ev; }
void nx9_tell_wait(HANDLE event) { nx_tell_wait(event); }
HANDLE nx9_off(void *dev, uint64_t name, unsigned *fit)
{
    VIRTIO_WDDM_Device *device = dev;
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    NX_OFF o = { .magic = NX_OFF_MAGIC, .name = name, .event = (uintptr_t)ev };
    D3DDDICB_ESCAPE e = { .hDevice = device->base.hRTDevice.handle, .pPrivateDriverData = &o, .PrivateDriverDataSize = sizeof(o) };
    HRESULT hr = device->base.KTCallbacks.pfnEscapeCb(device->base.pAdapter->hRTAdapter.handle, &e);
    static int n; if (FAILED(hr) && n++ < 5) ERROR("9: is the picture off the screen: 0x%08lx", hr);
    if (SUCCEEDED(hr) && fit) *fit = o.fit;
    if (SUCCEEDED(hr) && o.busy) return ev;
    if (ev) CloseHandle(ev);
    return NULL;
}
