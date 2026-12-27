# Turns a copy of virtio-d3d11 (WSL ~/wintc/nxd3d) into the Direct3D part of nxdisp. Run inside the copy.
import re,shutil,sys
G='/mnt/c/zte/woa-redmagic/gpu/umd/'; O=__import__('os').path.expanduser('~/wingpu-src/wingpu/virtio-d3d11/')
for f in ('adapter.c','adapter.h','device.c','device.h','dxgi.c','resource.c','resource.h'): shutil.copy(O+f,f)
for f in ('nxvk.c','nxvk.h','nxtag.h','shared.inc','blt.inc','async.inc'): shutil.copy(G+f,f)
def ed(p,*rs):
    s=open(p).read()
    for a,b in rs:
        assert s.count(a)==1,(p,s.count(a),a[:90]); s=s.replace(a,b)
    open(p,'w').write(s)
def cut(p,a,b,new=''):
    s=open(p).read(); i=s.index(a); j=s.index(b,i); open(p,'w').write(s[:i]+new+s[j:])
U='#include <virtio_wddm_uapi.h>\n'
for p in ('adapter.c','device.c','dxgi.c','resource.c','device.h'): ed(p,(U,''))
# adapter
ed('adapter.h',('    LUID luid;\n    VIRTIO_WDDM_CapsetMask supported_capsets;\n','    unsigned kernel_version, mode;\n'))
cut('adapter.c','extern void print_log_raw(','void virtio_wddm_log(const char *file, int line, const char *label, const char *format, ...) {\n    char buf','''#include "nxtag.h"
/* Lines go to C:\\ProgramData\\nxd3d\\<program>.log if that folder exists (made by hand for testing). */
extern void print_log_raw(const char *line) {
    static FILE *out;
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    BOOL first = FALSE;
    if (InitOnceBeginInitialize(&once, 0, &first, NULL) && first) {
        char exe[MAX_PATH] = "", p[MAX_PATH + 40];
        GetModuleFileNameA(NULL, exe, MAX_PATH - 1);
        const char *n = strrchr(exe, '\\\\');
        snprintf(p, sizeof(p), "C:\\\\ProgramData\\\\nxd3d\\\\%s.log", n ? n + 1 : "x");
        out = fopen(p, "a");
        InitOnceComplete(&once, 0, NULL);
    }
    if (!out) return;
    fprintf(out, "%6lu %5lu %5lu %s", GetTickCount() % 1000000, GetCurrentProcessId(), GetCurrentThreadId(), line);
    fflush(out);
}

''')
ed('adapter.c',('''    VIRTIO_WDDM_AdapterCaps adapter_caps;
    HRESULT hr = virtio_wddm_query_adapter(pArgs->pAdapterCallbacks, pArgs->hRTAdapter.handle, &adapter_caps);
    if (FAILED(hr))
        return hr;
''','''    NX_UMD_INFO info = { 0 };
    D3DDDICB_QUERYADAPTERINFO q = { .pPrivateDriverData = &info, .PrivateDriverDataSize = sizeof(info) };
    HRESULT hr = pArgs->pAdapterCallbacks->pfnQueryAdapterInfoCb(pArgs->hRTAdapter.handle, &q);
    if (FAILED(hr) || info.magic != NX_UMD_MAGIC) {
        ERROR("not our kernel driver: hr 0x%08lx magic %x", hr, info.magic);
        return FAILED(hr) ? hr : ERROR_GRAPHICS_DRIVER_MISMATCH;
    }
'''),('    adapter->luid = adapter_caps.luid;\n    adapter->supported_capsets = adapter_caps.capsets;\n','    adapter->kernel_version = info.version; adapter->mode = info.mode;\n'))
# device
ed('device.h',('#include <vulkan_d3dddi.h>\n\n#include "vk_bootstrap.h"','#include "nxvk.h"'),
  ('    VIRTIO_WDDM_VkBootstrap vk_bootstrap;\n    VkD3DDDICallbacks callbacks;\n','    NXVK nxvk;\n'),
  ('''    /* Kept alive for the lifetime of the instance: vkCreateInstance chains it
     * off `callbacks`, and the ICD reads the hooks out of it. */
    VkD3DDDIRuntimeAllocator runtime_allocator;

''',''),
  ('''    struct {
        D3DKMT_HANDLE queue;
        D3DKMT_HANDLE sync_object;
        void *fence_value;
    } paging;

''',''))
cut('device.h','/* Result of the most recent runtime allocation','SIZE_T APIENTRY virtio_wddm_calc_device_size')
ed('device.c',('#include <drm_hw.h>\n\n',''))
cut('device.c','__thread VIRTIO_WDDM_RuntimeAllocRecord','SIZE_T APIENTRY virtio_wddm_calc_device_size')
cut('device.c','    if (device->paging.queue) {','    if (device->present.context) {')
cut('device.c','static HRESULT create_paging_queue(','HRESULT APIENTRY virtio_wddm_create_device(')
ed('device.c',('device->callbacks.hRTDevice, device->base.hRTDevice.handle','(void *)device, device->base.hRTDevice.handle'),
  ('    virtio_wddm_vk_bootstrap_release(&device->vk_bootstrap);\n\n',''))
cut('device.c','    /* Chained off `callbacks` below.','#define LOAD_PROC(name)','''    if (!nxvk_open(&device->nxvk)) {
        ERROR("our Vulkan driver does not load: %lu", GetLastError());
        return E_FAIL;
    }
    PFN_vkGetInstanceProcAddr vk_GetInstanceProcAddr = device->nxvk.gipa;

''')
ed('device.c',('        .pNext = &device->vk_bootstrap.loading_list,\n',''),
  ('        .enabledExtensionCount = 1,\n        .ppEnabledExtensionNames = (const char *[]) { VK_LUNARG_DIRECT_DRIVER_LOADING_EXTENSION_NAME },\n',''),
  ('        .extension_count = 1,\n        .extension_names = (const char *[]) { VK_LUNARG_DIRECT_DRIVER_LOADING_EXTENSION_NAME },\n',''),
  ('"VirtIO D3D11 UMD"','"nxd3d"'))
cut('device.c','    INFO("%s: enumerating DXVK adapter by LUID','    INFO("%s: DXVK adapter=%p"','''    hr = IDXGIFactory4_EnumAdapters(factory, 0, &device->adapter);
    if (FAILED(hr)) {
        ERROR("no GPU for DXVK: 0x%lx", hr);
        IDXGIFactory4_Release(factory);
        return hr;
    }
''')
ed('device.c',('#define X(name) device->vk_##name = (PFN_vk##name) vk_GetInstanceProcAddr(device->vk_inst, "vk" #name);','    PFN_vkGetDeviceProcAddr vk_GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr) vk_GetInstanceProcAddr(device->vk_inst, "vkGetDeviceProcAddr");\n#define X(name) device->vk_##name = (PFN_vk##name) vk_GetInstanceProcAddr(device->vk_inst, "vk" #name);'))
cut('device.c',"    /* Turnip's WDDM transport creates its own KMT device",'    INFO("%s: D3D11 DDI version')
# resources
ed('resource.c',('#include <virgl_hw.h>\n',''))
cut('resource.c','static HRESULT create_shared_vk_image(','void update_subresource(','#include "nxtag.h"\n#include "shared.inc"\n\n')
cut('resource.c','    /* Native-context memory cannot import','    VERBOSE("%s: creating %s:','')
ed('resource.c',(', is_primary ? "x" : "y"','')) if 0 else None
s=open('resource.c').read()
i=s.index('    VERBOSE("%s: creating %s:'); j=s.index('    switch (pArgs->ResourceDimension) {\n        case D3D10DDIRESOURCE_TEXTURE2D: {',i)
s=s[:i]+'''    if ((is_shared || bind_present) && (pArgs->ResourceDimension == D3D10DDIRESOURCE_TEXTURE2D || pArgs->ResourceDimension == D3D10DDIRESOURCE_TEXTURECUBE)
        && usage != D3D11_USAGE_STAGING) {
        D3D11_TEXTURE2D_DESC1 desc = {
            .Width = resource->base.Width, .Height = resource->base.Height, .MipLevels = pArgs->MipLevels, .ArraySize = pArgs->ArraySize,
            .Format = pArgs->Format, .SampleDesc = pArgs->SampleDesc, .Usage = usage, .BindFlags = bind, .CPUAccessFlags = cpu_access, .MiscFlags = misc,
            .TextureLayout = D3D11_TEXTURE_LAYOUT_UNDEFINED,
        };
        if (pArgs->ResourceDimension == D3D10DDIRESOURCE_TEXTURECUBE) desc.MiscFlags |= D3D11_RESOURCE_MISC_TEXTURECUBE;
        hr = nx_create_shared(device, resource, pArgs, &desc, bind_present && pArgs->MipLevels == 1 && pArgs->ArraySize == 1 && pArgs->SampleDesc.Count == 1);
        if (SUCCEEDED(hr) && subresource_data) update_subresource(device, resource->base.pResource, subresource_data, desc.MipLevels * desc.ArraySize);
        free(subresource_data);
        if (FAILED(hr)) tritonSetError(&device->base, hr);
        return;
    }

'''+s[j:]
i=s.index('void APIENTRY virtio_wddm_open_resource('); j=s.index('void APIENTRY virtio_wddm_destroy_resource('); s=s[:i]+s[j:]
a='    if (resource->base.hKMAllocation != 0) {\n'; assert s.count(a)==1
s=s.replace(a,'    if (resource->base.hKMAllocation != 0 && !resource->opened) {     /* an opened one belongs to the runtime */\n')
open('resource.c','w').write(s)
ed('resource.h',('    VkImage image;\n','    VkImage image;\n    bool opened;\n'))
s=open('Makefile').read()
s=s.replace('resource.o vk_bootstrap.o','resource.o nxvk.o').replace('UMD_NAME := dx11um_virtio','UMD_NAME := nxd3d').replace('LTO?=-flto','LTO?=')
s=s.replace('-std=gnu23','-std=gnu23 -Wno-unknown-attributes -Wno-incompatible-pointer-types -Wno-macro-redefined -Wno-int-conversion').replace('$(CC) $(CFLAGS) $(CXXFLAGS)','$(CXX) $(CFLAGS) $(CXXFLAGS)')
s=re.sub(r'\$\(OBJCOPY\) --add-gnu-debuglink[^\n]*\n','true\n',s)
open('Makefile','w').write(s); shutil.copy('dx11um_virtio.def','nxd3d.def')
# copies with a new size, format or direction
ed('device.h',('    NXVK nxvk;\n','    NXVK nxvk;\n    void *blt[8];                       /* NX_BLT of dxgi.c */\n'))
s=open('dxgi.c').read()
i=s.index('HRESULT APIENTRY virtio_wddm_blt('); s=s[:i]+'#include <d3d11_1.h>\n#include "blt.inc"\n_Static_assert(sizeof(NX_BLT) <= 8 * sizeof(void *), "blt");\nvoid nx_blt_close(VIRTIO_WDDM_Device *device) { nx_blt_free((NX_BLT *)device->blt); }\n\n'+s[i:]
open('dxgi.c','w').write(s)
ed('dxgi.c',('    ASSERT(pArgs->Rotate == DXGI_DDI_MODE_ROTATION_IDENTITY);\n\n',''),
  ('    if (pArgs->Flags.Stretch || pArgs->Flags.Convert) {\n        TODO("Stretch/shrink or convert format");\n',
   '    if (pArgs->Flags.Resolve) {\n    } else if (pArgs->Flags.Stretch || pArgs->Flags.Convert || pArgs->Rotate > DXGI_DDI_MODE_ROTATION_IDENTITY) {\n        HRESULT hr = nx_blt(device, (NX_BLT *)device->blt, dst, src, pArgs);\n        if (FAILED(hr)) return hr;\n'))
s=open('device.c').read(); a='    if (device->present.context) {'; assert s.count(a)>=1
i=s.index(a); s=s[:i]+'    nx_blt_close(device);\n'+s[i:]
k=s.index('#include "device.h"')+len('#include "device.h"'); s=s[:k]+'\nvoid nx_blt_close(VIRTIO_WDDM_Device *device);'+s[k:]
open('device.c','w').write(s)
# presents do not wait for the GPU: the kernel driver does, in Windows' own queue
ed('device.h',("        HANDLE context;\n","        HANDLE context;\n        void *cmd; UINT cmd_size;\n        D3DDDI_ALLOCATIONLIST *al; UINT al_size;\n        D3DDDI_PATCHLOCATIONLIST *pl; UINT pl_size;\n"))
ed('device.c',("    device->present.context = context.hContext;\n    return S_OK;","    device->present.context = context.hContext;\n    device->present.cmd = context.pCommandBuffer; device->present.cmd_size = context.CommandBufferSize;\n    device->present.al = context.pAllocationList; device->present.al_size = context.AllocationListSize;\n    device->present.pl = context.pPatchLocationList; device->present.pl_size = context.PatchLocationListSize;\n    return S_OK;"))
ed('dxgi.c',("    DWORD wait = WaitForSingleObject(event, 10000);\n","    if (allow_async && nx_wait_in_kernel(device, event)) {     /* the GPU thread still has to set it: closed later */\n        nx_keep_event(event);\n        return S_OK;\n    }\n    DWORD wait = WaitForSingleObject(event, 10000);\n"),
  ("static HRESULT virtio_wddm_sync_with_present_context(VIRTIO_WDDM_Device *device) {",'#include "async.inc"\nstatic HRESULT virtio_wddm_sync_with_present_context(VIRTIO_WDDM_Device *device, bool allow_async) {'),
  ("    hr = virtio_wddm_sync_with_present_context(device);","    hr = virtio_wddm_sync_with_present_context(device, true);"),
  ("        HRESULT hr = virtio_wddm_sync_with_present_context(device);","        HRESULT hr = virtio_wddm_sync_with_present_context(device, false);"))
# x64 programs: the same interface as the ARM64 ones; the kernel driver is WDDM 1.3 and cannot serve the 2.0 one
q='thirdparty/triton/src/virtio/neptune/triton/tritonDDI.c'; t=open(q).read(); t=t.replace('        int want = 20;\n','        int want = 0;\n'); assert 'int want = 20' not in t; open(q,'w').write(t)
# a flush only has to hand the work over
ed('thirdparty/dxvk/src/d3d11/d3d11_context_imm.cpp',('    m_submissionFence->wait(m_submissionId);\n',
   '    if (nx_flush_waits()) {\n      m_submissionFence->wait(m_submissionId);\n    } else {\n      SynchronizeCsThread(m_flushSeqNum);\n      m_device->lockSubmission();\n      m_device->unlockSubmission();\n    }\n'),
   ('namespace dxvk {\n','extern "C" int nx_flush_waits(void);\nnamespace dxvk {\n'))
ed('resource.c',('    resource->base.MiscFlags     = pArgs->MiscFlags;\n','    resource->base.MiscFlags     = pArgs->MiscFlags;\n    if (pArgs->MiscFlags & 0x200 /* GDI compatible */) { extern int nx_gdi_used; nx_gdi_used = 1; }\n'))
# freeing shared pictures
ed('resource.c',('    if (resource->base.pResource) {\n        ID3D11Resource_Release(resource->base.pResource);\n    }\n\n    if (resource->image != VK_NULL_HANDLE) {',
   '    /* recorded work may still use it: hand that over first, then the kernel keeps the memory until the GPU is done */\n    if ((resource->image != VK_NULL_HANDLE || resource->memory != VK_NULL_HANDLE) && device->base.pCtx1) ID3D11DeviceContext1_Flush(device->base.pCtx1);\n\n    if (resource->base.pResource) {\n        ID3D11Resource_Release(resource->base.pResource);\n    }\n\n    if (resource->image != VK_NULL_HANDLE) {'))
# where presents spend their time (log line every 500)
ed('dxgi.c',('    hr = device->dxgi_callbacks->pfnPresentCb(device->base.hRTDevice.handle, &present);\n',
  '    double p1 = nx_ms();\n    hr = device->dxgi_callbacks->pfnPresentCb(device->base.hRTDevice.handle, &present);\n    nx_present_time(p0, p1, nx_ms());\n'),('    hr = virtio_wddm_sync_with_present_context(device, true);\n',
  '    double p0 = nx_ms();\n    hr = virtio_wddm_sync_with_present_context(device, true);\n'))
print('ported')

# full screen on the turned desktop
exec(open(G+'turn.py').read())

# a lost device is reported
exec(open(G+'lost.py').read())
