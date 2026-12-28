// SPDX-License-Identifier: AGPL-3.0-or-later (part of nxd3d)
// at the end of resource.c: pictures of the Direct3D 9 part that Windows, the panel or other programs use too
#include "nine.h"
unsigned nx9_d3dfmt(unsigned f) { return nx_d3dfmt((DXGI_FORMAT)f); }
static D3D11_TEXTURE2D_DESC1 nx9_desc(const NX9_DESC *d)
{
    return (D3D11_TEXTURE2D_DESC1) { .Width = d->w, .Height = d->h, .MipLevels = d->mips ? d->mips : 1, .ArraySize = d->layers ? d->layers : 1, .Format = d->dxgi,
                                     .SampleDesc = { 1, 0 }, .BindFlags = d->bind, .MiscFlags = d->misc };
}
void nx9_drop(void *dev, NX9_PIC *p)
{
    VIRTIO_WDDM_Device *device = dev;
    if (p->image) device->vk_DestroyImage(device->vk, (VkImage)p->image, NULL);
    if (p->mem) device->vk_FreeMemory(device->vk, (VkDeviceMemory)p->mem, NULL);
    p->image = p->mem = 0;
}
HRESULT nx9_make(void *dev, HANDLE rt, const NX9_DESC *d, unsigned count, NX9_PIC *out, unsigned *km)
{
    VIRTIO_WDDM_Device *device = dev;
    D3D11_TEXTURE2D_DESC1 desc = nx9_desc(d);
    NX_TAG tag[16];
    D3DDDI_ALLOCATIONINFO2 info[16] = { 0 };
    unsigned i = 0, fmt = nx_d3dfmt(d->dxgi);
    HRESULT hr = E_FAIL;
    if (count > 16) return E_INVALIDARG;
    memset(out, 0, count * sizeof(*out));
    for (; i < count; i++) {
        VkDeviceMemory mem = VK_NULL_HANDLE; VkImage image = VK_NULL_HANDLE;
        bool direct = d->primary && desc.Width == NX_SLOT_W && desc.Height == NX_SLOT_H && (fmt == 21 || fmt == 22);
        hr = E_FAIL;
        if (direct) hr = nx_image(device, &desc, true, NX_SLOT_NAME, 0, NX_SLOT_PITCH, &mem, &image);
        if (FAILED(hr)) { direct = false; hr = nx_image(device, &desc, d->linear, 0, 0, 0, &mem, &image); }
        if (FAILED(hr)) goto fail;
        out[i] = (NX9_PIC) { .mem = (uint64_t)mem, .image = (uint64_t)image, .name = device->nxvk.memory_name(mem), .direct = direct };
        tag[i] = (NX_TAG) {
            .magic = NX_TAG_MAGIC, .flags = d->primary ? NX_TAG_PRIMARY : 0, .name = out[i].name, .width = d->w, .height = d->h, .format = fmt, .dxgi = d->dxgi,
            .layout = !d->linear, .bind = d->bind, .misc = d->misc, .mips = desc.MipLevels, .layers = desc.ArraySize,
            .source = d->source, .turn = d->turn, .mode_w = d->mode_w, .mode_h = d->mode_h, .hz_num = d->hz_num, .hz_den = d->hz_den,
        };
        if (!tag[i].name) { hr = E_FAIL; i++; goto fail; }
        if (d->linear) {
            VkImageSubresource sub = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT };
            VkSubresourceLayout l;
            device->vk_GetImageSubresourceLayout(device->vk, image, &sub, &l);
            if (direct) { l.offset = 0; l.rowPitch = NX_SLOT_PITCH; }
            tag[i].offset = l.offset; out[i].pitch = tag[i].pitch = l.rowPitch; tag[i].size = (uint64_t)tag[i].pitch * d->h;
        }
        info[i].pPrivateDriverData = &tag[i]; info[i].PrivateDriverDataSize = sizeof(tag[i]); info[i].VidPnSourceId = d->source; info[i].Flags.Primary = !!d->primary;
    }
    D3DDDICB_ALLOCATE al = { .hResource = rt, .NumAllocations = count, .pAllocationInfo2 = info };
    hr = device->base.KTCallbacks.pfnAllocateCb(device->base.hRTDevice.handle, &al);
    INFO("9: %u %s%s %ux%u dxgi %u turn %u mode %ux%u: kernel %x hr 0x%08lx", count, out[0].direct ? "direct " : "", d->primary ? "primary" : "shared", d->w, d->h, d->dxgi,
         d->turn, d->mode_w, d->mode_h, info[0].hAllocation, hr);
    if (FAILED(hr)) goto fail;
    for (unsigned k = 0; k < count; k++) out[k].alloc = info[k].hAllocation;
    if (km) *km = al.hKMResource;
    return S_OK;
fail:
    while (i--) nx9_drop(dev, &out[i]);
    return hr;
}
HRESULT nx9_open(void *dev, const void *data, unsigned bytes, NX9_DESC *d, NX9_PIC *out)
{
    VIRTIO_WDDM_Device *device = dev;
    const NX_TAG *t = data;
    if (!t || bytes < sizeof(*t) || t->magic != NX_TAG_MAGIC || !t->name) { ERROR("9: open: %s", !t || bytes < sizeof(*t) ? "no tag" : t->magic != NX_TAG_MAGIC ? "not our tag" : "no name"); return E_INVALIDARG; }
    *d = (NX9_DESC) { .w = t->width, .h = t->height, .dxgi = t->dxgi ? t->dxgi : nx_dxgifmt(t->format), .bind = t->bind ? t->bind : D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                      .misc = t->misc, .mips = t->mips ? t->mips : 1, .layers = t->layers ? t->layers : 1, .linear = !t->layout, .given = 1 };
    D3D11_TEXTURE2D_DESC1 desc = nx9_desc(d);
    VkDeviceMemory mem = VK_NULL_HANDLE; VkImage image = VK_NULL_HANDLE;
    HRESULT hr = nx_image(device, &desc, !t->layout, t->name, t->offset, t->layout ? 0 : t->pitch, &mem, &image);
    INFO("9: open %ux%u dxgi %u pitch %u kind %u: 0x%08lx", t->width, t->height, desc.Format, t->pitch, t->kind, hr);
    if (FAILED(hr)) return hr;
    *out = (NX9_PIC) { .mem = (uint64_t)mem, .image = (uint64_t)image, .name = t->name, .pitch = t->pitch };
    return S_OK;
}
