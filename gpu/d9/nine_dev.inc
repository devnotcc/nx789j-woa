// SPDX-License-Identifier: AGPL-3.0-or-later (part of nxd3d)
// at the end of device.c
#include "nine.h"
void *nx9_new(HANDLE rtDevice, HANDLE rtAdapter, const void *cb)
{
    struct { VIRTIO_WDDM_Device d; VIRTIO_WDDM_Adapter a; } *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->a.base.hRTAdapter.handle = rtAdapter;
    p->d.base.pAdapter = &p->a.base; p->d.base.hRTDevice.handle = rtDevice;
    p->d.base.KTCallbacks = *(const D3DDDI_DEVICECALLBACKS *)cb;
    if (!nxvk_open(&p->d.nxvk)) { free(p); return NULL; }
    return p;
}
int nx9_vulkan(void *dev, void *gipa, void *instance, void *phys, void *vkdev)
{
    VIRTIO_WDDM_Device *device = dev;
    PFN_vkGetInstanceProcAddr gi = gipa;
    PFN_vkGetDeviceProcAddr gd = (PFN_vkGetDeviceProcAddr)gi(instance, "vkGetDeviceProcAddr");
    device->vk_inst = instance; device->vk_phys = phys; device->vk = vkdev;
#define X(name) device->vk_##name = (PFN_vk##name)gi(instance, "vk" #name); if (!device->vk_##name) return 0;
    VK_INSTANCE_FUNCTION_LIST
#undef X
#define X(name) device->vk_##name = (PFN_vk##name)gd(vkdev, "vk" #name); if (!device->vk_##name) return 0;
    VK_DEVICE_FUNCTION_LIST
#undef X
    return 1;
}
HRESULT nx9_context(void *dev) { return create_present_context(dev); }
HANDLE nx9_ctx(void *dev) { return ((VIRTIO_WDDM_Device *)dev)->present.context; }
void nx9_free(void *dev)
{
    VIRTIO_WDDM_Device *device = dev;
    if (device->present.context) {
        D3DDDICB_DESTROYCONTEXT a = { .hContext = device->present.context };
        device->base.KTCallbacks.pfnDestroyContextCb(device->base.hRTDevice.handle, &a);
    }
    free(device);
}
