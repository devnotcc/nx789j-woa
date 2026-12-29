// SPDX-License-Identifier: AGPL-3.0-or-later (part of nxd3d)
// Direct3D 9 part of nxd3d: what the C side (kernel allocations, shared pictures) gives the C++ side (nine.cpp).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { uint64_t mem, image; unsigned alloc; uint64_t name; unsigned pitch; int direct; } NX9_PIC;
typedef struct {
    unsigned w, h, dxgi, bind, misc, mips, layers;
    int linear, primary, given;                 // given: made from another program's tag, all of the above is filled in from it
    unsigned source, turn, mode_w, mode_h, hz_num, hz_den;
} NX9_DESC;
void *nx9_new(HANDLE rtDevice, HANDLE rtAdapter, const void *callbacks);
int nx9_vulkan(void *dev, void *gipa, void *instance, void *phys, void *vkdev);
void nx9_free(void *dev);
HRESULT nx9_context(void *dev);
HRESULT nx9_make(void *dev, HANDLE rtResource, const NX9_DESC *d, unsigned count, NX9_PIC *out, unsigned *kmResource);
HRESULT nx9_open(void *dev, const void *tag, unsigned bytes, NX9_DESC *d, NX9_PIC *out);
void nx9_drop(void *dev, NX9_PIC *p);
HANDLE nx9_off(void *dev, uint64_t name, unsigned *fit);       // event to wait for before drawing into it again, or NULL
int nx9_wait_in_kernel(void *dev, HANDLE event);
HANDLE nx9_tell(void *dev, unsigned alloc, int *resident);     // the same for a picture Windows' compositor has
void nx9_tell_wait(HANDLE event);
HANDLE nx9_ctx(void *dev);
unsigned nx9_d3dfmt(unsigned dxgi);
void virtio_wddm_log(const char *file, int line, const char *label, const char *format, ...);
#ifdef __cplusplus
}
#endif
