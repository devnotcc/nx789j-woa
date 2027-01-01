// Pictures that other programs, the desktop or the screen use too. The memory is made by our Vulkan driver (or by nxdisp for
// window surfaces) and has a name; the WDDM allocation only carries an NX_TAG with that name and the layout.
static unsigned nx_d3dfmt(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return 21;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS: case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return 22;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return 32;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: case DXGI_FORMAT_R10G10B10A2_UNORM: return 31;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: case DXGI_FORMAT_R16G16B16A16_FLOAT: return 113;
    default: return 0;
    }
}
static DXGI_FORMAT nx_dxgifmt(unsigned f)
{
    switch (f) {
    case 21: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case 22: return DXGI_FORMAT_B8G8R8X8_UNORM;
    case 31: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case 32: case 33: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case 113: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}
static bool nx_depth(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: case DXGI_FORMAT_D32_FLOAT: case DXGI_FORMAT_D24_UNORM_S8_UINT: case DXGI_FORMAT_D16_UNORM: return true;
    default: return false;
    }
}

// name 0: new memory. Otherwise that memory, linear with the given pitch unless pitch is 0.
static HRESULT nx_image(VIRTIO_WDDM_Device *device, const D3D11_TEXTURE2D_DESC1 *desc, bool linear, uint64_t name, uint64_t offset, uint64_t pitch,
                        VkDeviceMemory *memory, VkImage *image)
{
    VkSubresourceLayout plane = { .offset = 0, .rowPitch = pitch };
    VkImageDrmFormatModifierExplicitCreateInfoEXT mod = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
        .drmFormatModifier = 0, .drmFormatModifierPlaneCount = 1, .pPlaneLayouts = &plane,
    };
    bool given = linear && pitch;
    VkImageFormatListCreateInfo list = { .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .pNext = given ? &mod : NULL };
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &list,
        .flags = VK_IMAGE_CREATE_EXTENDED_USAGE_BIT,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = dxgi_to_vk_format(desc->Format),
        .extent = { desc->Width, desc->Height, 1 },
        .mipLevels = desc->MipLevels ? desc->MipLevels : 1,
        .arrayLayers = desc->ArraySize ? desc->ArraySize : 1,
        .samples = dxgi_to_vk_sample_count(desc->SampleDesc.Count),
        .tiling = given ? VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT : linear ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    ci.usage |= nx_depth(desc->Format) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (desc->BindFlags & D3D11_BIND_UNORDERED_ACCESS) ci.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    if (dxgi_to_vk_format_family(desc->Format, &list.pViewFormats, &list.viewFormatCount)) ci.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    if (desc->MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE) ci.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    if (ci.format == VK_FORMAT_UNDEFINED || !ci.samples) { ERROR("shared picture: format %u, %u samples", desc->Format, desc->SampleDesc.Count); return E_INVALIDARG; }

    VkResult r = device->vk_CreateImage(device->vk, &ci, NULL, image);
    if (r != VK_SUCCESS) { *image = VK_NULL_HANDLE; ERROR("shared picture %ux%u format %u: %s", desc->Width, desc->Height, desc->Format, vk_result_to_str(r)); return E_OUTOFMEMORY; }
    VkImageMemoryRequirementsInfo2 ri = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2, .image = *image };
    VkMemoryRequirements2 rq = { .sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2 };
    device->vk_GetImageMemoryRequirements2(device->vk, &ri, &rq);
    uint32_t bits = rq.memoryRequirements.memoryTypeBits;
    // linear ones are read by the CPU as well (window contents Windows copies itself)
    ssize_t t = linear || name ? vulkan_find_mem_type(device, VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, bits) : -1;
    if (t < 0) t = vulkan_find_mem_type(device, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, bits);
    VkMemoryDedicatedAllocateInfo ded = { .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = *image };
    VkMemoryAllocateInfo mi = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &ded, .allocationSize = rq.memoryRequirements.size + offset,
                                .memoryTypeIndex = t < 0 ? 0 : (uint32_t)t };
    if (name) device->nxvk.import_next(name);
    r = device->vk_AllocateMemory(device->vk, &mi, NULL, memory);
    if (name) device->nxvk.import_next(0);
    if (r != VK_SUCCESS) *memory = VK_NULL_HANDLE;
    else {
        VkBindImageMemoryInfo bi = { .sType = VK_STRUCTURE_TYPE_BIND_IMAGE_MEMORY_INFO, .image = *image, .memory = *memory, .memoryOffset = offset };
        r = device->vk_BindImageMemory2(device->vk, 1, &bi);
    }
    if (r != VK_SUCCESS) {
        ERROR("shared picture %ux%u: memory %s (need %llu)", desc->Width, desc->Height, vk_result_to_str(r), (unsigned long long)mi.allocationSize);
        device->vk_DestroyImage(device->vk, *image, NULL); *image = VK_NULL_HANDLE;
        if (*memory) { device->vk_FreeMemory(device->vk, *memory, NULL); *memory = VK_NULL_HANDLE; }
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

static HRESULT nx_wrap(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *res, const D3D11_TEXTURE2D_DESC1 *desc)
{
    ID3D11Texture2D *tex = NULL;
    HRESULT hr = DXVK_IDXGIVkInteropDevice1_CreateTexture2DFromVkImage(device->base.pDev1, desc, res->image, &tex);
    if (FAILED(hr) || !tex) { ERROR("shared picture: DXVK refused it: 0x%08lx", hr); return FAILED(hr) ? hr : E_FAIL; }
    res->base.pResource = (ID3D11Resource *)tex;
    return S_OK;
}

// For our Vulkan driver's windows (nx_flip.inc): the next texture this thread makes is not new memory but a linear picture in the
// memory of that name. The Direct3D runtime calls the driver on the program's own thread, so nothing else can get in between.
static __thread struct { uint64_t name, offset; uint32_t pitch; } nx_next;
__declspec(dllexport) void nx_next_texture(uint64_t name, uint64_t offset, uint32_t pitch) { nx_next.name = name; nx_next.offset = offset; nx_next.pitch = pitch; }
static HRESULT nx_create_given(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *res)
{
    D3D11_TEXTURE2D_DESC1 d = { .Width = res->base.Width, .Height = res->base.Height, .MipLevels = 1, .ArraySize = 1, .Format = res->base.Format,
                                .SampleDesc = { 1, 0 }, .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_SHADER_RESOURCE };
    HRESULT hr = nx_image(device, &d, true, nx_next.name, nx_next.offset, nx_next.pitch, &res->memory, &res->image);
    nx_next.name = 0;
    return FAILED(hr) ? hr : nx_wrap(device, res, &d);
}

static bool nx_small_mode(const D3D11DDIARG_CREATERESOURCE *a)
{
    const DXGI_DDI_MODE_DESC *m = &a->pPrimaryDesc->ModeDesc;
    return m->Width && m->Height && m->Width <= NX_SLOT_W && m->Height <= NX_SLOT_H && (m->Width != NX_SLOT_W || m->Height != NX_SLOT_H);
}
static HRESULT nx_create_plain(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *res, const D3D11DDIARG_CREATERESOURCE *a, D3D11_TEXTURE2D_DESC1 *desc,
                                bool linear)
{
    bool primary = res->base.IsPresentable;
    HRESULT hr = E_FAIL;
    unsigned fmt = nx_d3dfmt(desc->Format);
    // The display reads only the boot picture's memory: a full-size picture drawn there needs no copy
    bool direct = primary && linear && desc->Width == NX_SLOT_W && desc->Height == NX_SLOT_H && (fmt == 21 || fmt == 22);
    if (direct) hr = nx_image(device, desc, true, NX_SLOT_NAME, 0, NX_SLOT_PITCH, &res->memory, &res->image);
    if (FAILED(hr)) { direct = false; hr = nx_image(device, desc, linear, 0, 0, 0, &res->memory, &res->image); }
    if (FAILED(hr)) return hr;
    NX_TAG tag = {
        .magic = NX_TAG_MAGIC, .flags = primary ? NX_TAG_PRIMARY : 0, .name = device->nxvk.memory_name(res->memory),
        .width = desc->Width, .height = desc->Height, .format = nx_d3dfmt(desc->Format), .dxgi = desc->Format, .layout = !linear,
        .bind = desc->BindFlags, .misc = desc->MiscFlags, .mips = desc->MipLevels, .layers = desc->ArraySize,
    };
    if (!tag.name) { ERROR("shared picture: no name"); return E_FAIL; }
    if (linear) {
        VkImageSubresource sub = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT };
        VkSubresourceLayout l;
        device->vk_GetImageSubresourceLayout(device->vk, res->image, &sub, &l);
        if (direct) { l.offset = 0; l.rowPitch = NX_SLOT_PITCH; }
        tag.offset = l.offset; tag.pitch = l.rowPitch; tag.size = (uint64_t)tag.pitch * tag.height;
    }
    if (primary) {
        res->shown = tag.name;                                  // nx_off() asks by this name: tearing, and how a smaller mode fills the panel
        tag.source = a->pPrimaryDesc->VidPnSourceId;
        tag.turn = a->pPrimaryDesc->ModeDesc.Rotation;
        if (nx_small_mode(a) && desc->Width == NX_SLOT_W && desc->Height == NX_SLOT_H) { tag.mode_w = a->pPrimaryDesc->ModeDesc.Width; tag.mode_h = a->pPrimaryDesc->ModeDesc.Height; }
        unsigned mf = nx_d3dfmt(a->pPrimaryDesc->ModeDesc.Format);
        if (mf && mf != tag.format) tag.mode_fmt = mf;
        INFO("primary mode %ux%u rotation %u flags %x driver flags %x", a->pPrimaryDesc->ModeDesc.Width, a->pPrimaryDesc->ModeDesc.Height, tag.turn,
             a->pPrimaryDesc->Flags, a->pPrimaryDesc->DriverFlags);
        tag.hz_num = a->pPrimaryDesc->ModeDesc.RefreshRate.Numerator; tag.hz_den = a->pPrimaryDesc->ModeDesc.RefreshRate.Denominator;
    }
    D3DDDI_ALLOCATIONINFO2 info = { .pPrivateDriverData = &tag, .PrivateDriverDataSize = sizeof(tag), .VidPnSourceId = tag.source, .Flags.Primary = primary };
    D3DDDICB_ALLOCATE al = { .hResource = res->base.hRTResource.handle, .NumAllocations = 1, .pAllocationInfo2 = &info };
    hr = device->base.KTCallbacks.pfnAllocateCb(device->base.hRTDevice.handle, &al);
    INFO("%s %ux%u format %u pitch %u bind %x misc %x: kernel %x hr 0x%08lx", direct ? "direct primary" : primary ? "primary" : "shared", tag.width, tag.height, tag.dxgi, tag.pitch,
         tag.bind, tag.misc, info.hAllocation, hr);
    if (FAILED(hr)) return hr;
    res->base.hKMAllocation = info.hAllocation;
    res->base.hKMResource = al.hKMResource;
    return nx_wrap(device, res, desc);
}

// Full screen while the desktop is turned: Windows leaves the turning to the driver. The game gets a picture of its own the way it
// sees the screen, the panel an upright one; nx_turn() in the present brings one into the other.
static HRESULT nx_create_shared(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *res, const D3D11DDIARG_CREATERESOURCE *a, D3D11_TEXTURE2D_DESC1 *desc,
                                bool linear)
{
    unsigned turn = res->base.IsPresentable && linear && !(a->pPrimaryDesc->Flags & DXGI_DDI_PRIMARY_NONPREROTATED) ? a->pPrimaryDesc->ModeDesc.Rotation : 0;
    D3D11_TEXTURE2D_DESC1 up = *desc;
    ID3D11Texture2D *own = NULL;
    HRESULT hr;
    if (turn < DXGI_DDI_MODE_ROTATION_ROTATE90 || turn > DXGI_DDI_MODE_ROTATION_ROTATE270) turn = 0;
    // a screen mode smaller than the panel: the panel's picture has the panel's size all the same
    bool small = res->base.IsPresentable && linear && nx_small_mode(a);
    // Windows shows a mode in the format the game wants, the panel takes only blue-green-red: nx_turn() changes that as well.
    unsigned fmt = nx_d3dfmt(desc->Format);
    bool other = res->base.IsPresentable && linear && fmt && fmt != 21 && fmt != 22;
    if (!turn && !small && !other) return nx_create_plain(device, res, a, desc, linear);
    if (turn && turn != DXGI_DDI_MODE_ROTATION_ROTATE180) { up.Width = desc->Height; up.Height = desc->Width; }
    if (small) { up.Width = NX_SLOT_W; up.Height = NX_SLOT_H; }
    D3D11_TEXTURE2D_DESC d = { .Width = desc->Width, .Height = desc->Height, .MipLevels = 1, .ArraySize = 1, .Format = desc->Format, .SampleDesc = desc->SampleDesc,
                               .Usage = D3D11_USAGE_DEFAULT, .BindFlags = desc->BindFlags | D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE };
    // the copy to the panel must take the values as they are: no "srgb" picture, the views may still be
    if (d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (FAILED(hr = ID3D11Device1_CreateTexture2D(device->base.pDev1, &d, NULL, &own))) return hr;
    if (other) up.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    up.BindFlags |= D3D11_BIND_RENDER_TARGET;
    if (FAILED(hr = nx_create_plain(device, res, a, &up, linear))) { ID3D11Texture2D_Release(own); return hr; }
    res->scan = res->base.pResource; res->turn = turn;
    res->base.pResource = (ID3D11Resource *)own;
    return S_OK;
}

void APIENTRY virtio_wddm_open_resource(D3D10DDI_HDEVICE hDevice, const D3D10DDIARG_OPENRESOURCE *a, D3D10DDI_HRESOURCE hResource, D3D10DDI_HRTRESOURCE rt)
{
    VIRTIO_WDDM_Device *device = hDevice.pDrvPrivate;
    VIRTIO_WDDM_Resource *res = hResource.pDrvPrivate;
    const NX_TAG *t = a->NumAllocations == 1 ? a->pOpenAllocationInfo2->pPrivateDriverData : NULL;
    HRESULT hr = E_INVALIDARG;
    memset(res, 0, sizeof(*res));
    if (!t || a->pOpenAllocationInfo2->PrivateDriverDataSize < sizeof(*t) || t->magic != NX_TAG_MAGIC || !t->name) {
        ERROR("open: %u allocations, %s", a->NumAllocations, !t ? "no tag" : t->magic != NX_TAG_MAGIC ? "not our tag" : "memory without a name");
        tritonSetError(&device->base, hr);
        return;
    }
    res->base.hRTResource = rt;
    res->base.Dimension = D3D10DDIRESOURCE_TEXTURE2D;
    res->base.BindFlags = D3D10_DDI_BIND_RENDER_TARGET | D3D10_DDI_BIND_PRESENT | D3D10_DDI_BIND_SHADER_RESOURCE;
    res->base.MiscFlags = D3D10_DDI_RESOURCE_MISC_SHARED;
    res->base.hKMResource = a->hKMResource.handle;
    res->base.hKMAllocation = a->pOpenAllocationInfo2->hAllocation;
    res->base.Format = t->dxgi ? (DXGI_FORMAT)t->dxgi : nx_dxgifmt(t->format);
    res->base.Width = t->width; res->base.Height = t->height; res->base.Depth = 1;
    res->base.MipLevels = t->mips ? t->mips : 1; res->base.ArraySize = t->layers ? t->layers : 1;
    res->base.SampleDesc.Count = 1;
    res->opened = true;
    D3D11_TEXTURE2D_DESC1 desc = {
        .Width = t->width, .Height = t->height, .MipLevels = res->base.MipLevels, .ArraySize = res->base.ArraySize, .Format = res->base.Format,
        .SampleDesc = res->base.SampleDesc, .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = t->bind ? t->bind : D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, .MiscFlags = t->misc ? t->misc : D3D11_RESOURCE_MISC_SHARED,
    };
    hr = nx_image(device, &desc, !t->layout, t->name, t->offset, t->layout ? 0 : t->pitch, &res->memory, &res->image);
    if (SUCCEEDED(hr)) hr = nx_wrap(device, res, &desc);
    VERBOSE("open %ux%u format %u pitch %u kind %u: 0x%08lx", t->width, t->height, desc.Format, t->pitch, t->kind, hr);
    if (FAILED(hr)) tritonSetError(&device->base, hr);
}

// May this picture be stored the GPU's own compressed way? dwm reads it with the GPU then, and turning it by 90 degrees is much cheaper.
// Not for the screen's own pictures, not for what GDI draws into, not for the copying way of presenting (the kernel copies those by CPU, line by line).
static bool nx_packed(const D3D11DDIARG_CREATERESOURCE *a, bool primary, bool shared)
{
    unsigned w = a->pMipInfoList ? a->pMipInfoList[0].TexelWidth : 0, h = a->pMipInfoList ? a->pMipInfoList[0].TexelHeight : 0;
    bool ok = !primary && shared && (a->BindFlags & D3D10_DDI_BIND_PRESENT) && !(a->MiscFlags & (0x200 | 0x2000)) && !a->MapFlags && a->Usage == D3D10_DDI_USAGE_DEFAULT
              && w >= 256 && h >= 256 && GetFileAttributesA("C:/ProgramData/nxd3d/linear.on") == INVALID_FILE_ATTRIBUTES;
    if (a->BindFlags & D3D10_DDI_BIND_PRESENT) INFO("window picture %ux%u format %u bind %x misc %x usage %u map %x primary %d: %s", w, h, a->Format, a->BindFlags, a->MiscFlags, a->Usage,
                                                    a->MapFlags, primary, ok ? "packed" : "linear");
    return ok;
}
