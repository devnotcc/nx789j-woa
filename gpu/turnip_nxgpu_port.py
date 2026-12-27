# Applies the nxgpu kernel backend to a Mesa tree (run inside the tree, once): python3 turnip_nxgpu_port.py
import re,sys
def edit(p,*rs):
    s=open(p).read()
    for a,b in rs:
        assert s.count(a)==1,(p,a,s.count(a)); s=s.replace(a,b)
    open(p,'w').write(s)
V='src/freedreno/vulkan/'
edit('meson.options',("'wsl', 'darwin']","'wsl', 'darwin', 'nxgpu']"))
edit(V+'meson.build',("if freedreno_kmds.contains('msm')\n  tu_flags","if freedreno_kmds.contains('nxgpu')\n  tu_flags += '-DTU_HAS_NXGPU'\n  libtu_files += files('tu_knl_nxgpu.cc')\n  tu_link_args += ['-lpthread']\nendif\n\nif freedreno_kmds.contains('msm')\n  tu_flags"))
edit(V+'tu_knl.h',("VkResult tu_knl_darwin_load(struct tu_instance *instance);\n","VkResult tu_knl_darwin_load(struct tu_instance *instance);\nVkResult tu_knl_nxgpu_load(struct tu_instance *instance);\n"))
edit(V+'tu_knl.cc',
 ("#include <sys/mman.h>\n","#ifndef _WIN32\n#include <sys/mman.h>\n#endif\n"),
 ("   if (reserve) {\n      void *map = mmap","#ifndef _WIN32 /* nxgpu: every BO is never_unmap */\n   if (reserve) {\n      void *map = mmap"),
 ("      munmap(bo->map, bo->size);\n   }\n","      munmap(bo->map, bo->size);\n   }\n#endif\n"),
 ("#elif defined(TU_HAS_DARWIN)\n","#elif defined(TU_HAS_NXGPU)\n   return tu_knl_nxgpu_load(container_of(vk_instance, struct tu_instance, vk));\n#elif defined(TU_HAS_DARWIN)\n"),
 ("                              struct vk_physical_device **out)\n{\n","                              struct vk_physical_device **out)\n{\n#ifdef _WIN32\n   return VK_ERROR_INCOMPATIBLE_DRIVER;\n#else\n"))
s=open(V+'tu_knl.cc').read().rstrip(); assert s.endswith('}'); open(V+'tu_knl.cc','w').write(s[:-1]+'#endif\n}\n')
edit(V+'tu_device.cc',("#ifndef __APPLE__\n   /* Darwin has no pthread_condattr_setclock","#if !defined(__APPLE__) && !defined(_WIN32)\n   /* Darwin has no pthread_condattr_setclock"),
 ("#ifdef __APPLE__\n/* iPadOS has no Khronos loader","#if defined(__APPLE__) || defined(_WIN32)\n/* iPadOS has no Khronos loader"))
edit(V+'tu_cmd_buffer.cc',("#if defined(__APPLE__) && defined(__aarch64__)","#if (defined(__APPLE__) || defined(_WIN32)) && defined(__aarch64__)"))

# Linux-only helpers: shader dumps to disk, GPU progress over UDP, device tree, build-id cache
R='src/freedreno/common/freedreno_rd_output'
edit(R+'.h',("#include <zlib.h>\n","#ifndef _WIN32\n#include <zlib.h>\n#else\n#include <limits.h>\ntypedef void *gzFile;\n#endif\n"))
def stub(p,body):
    s=open(p).read(); open(p,'w').write('#ifdef _WIN32\n'+body+'#else\n'+s+'#endif\n')
stub(R+'.c','''#include "freedreno_rd_output.h"
struct fd_rd_dump_env fd_rd_dump_env;
void fd_rd_dump_env_init(void) {}
void fd_rd_output_init(struct fd_rd_output *output, const char *output_name) {}
void fd_rd_output_fini(struct fd_rd_output *output) {}
bool fd_rd_output_begin(struct fd_rd_output *output, uint32_t frame, uint32_t submit_idx) { return false; }
void fd_rd_output_write_section(struct fd_rd_output *output, enum rd_sect_type type, const void *buffer, int size) {}
void fd_rd_output_end(struct fd_rd_output *output) {}
''')
stub(V+'tu_cs_breadcrumbs.cc','''#include "tu_cs.h"
#include "tu_device.h"
void tu_breadcrumbs_init(struct tu_device *device) {}
void tu_breadcrumbs_finish(struct tu_device *device) {}
void tu_cs_emit_sync_breadcrumb(struct tu_cs *cs, uint8_t opcode, uint16_t cnt) {}
''')
edit('src/freedreno/perfcntrs/meson.build',("  'freedreno_dt.c',\n",""))
edit('src/freedreno/ir3/ir3_disk_cache.c',("ir3_disk_cache_init(struct ir3_compiler *compiler)\n{\n","ir3_disk_cache_init(struct ir3_compiler *compiler)\n{\n#ifndef _WIN32 /* no build id there */\n"),
 ("   compiler->disk_cache = disk_cache_create(renderer, timestamp, driver_flags);\n","   compiler->disk_cache = disk_cache_create(renderer, timestamp, driver_flags);\n#endif\n"))
edit('src/freedreno/ir3/ir3_parser_support.c',("#include <math.h>\n","#include <math.h>\n#include <pthread.h>\n"))

def late():
    p=V+'tu_shader.cc'; t=open(p).read(); n=t.count('pthread_mutex_lock(&dev->pipeline_mutex)')+t.count('pthread_mutex_lock(&device->pipeline_mutex)')
    assert n and n==t.count('pthread_mutex_lock('),n
    open(p,'w').write(t.replace('pthread_mutex_lock(','mtx_lock(').replace('pthread_mutex_unlock(','mtx_unlock('))   # it is a mtx_t
    p=V+'tu_device.cc'; t=open(p).read(); assert 'getpagesize()' in t; open(p,'w').write(t.replace('getpagesize()','(int)os_page_size'))
late()
def exports():
    open(V+'nxgpu.def','w').write('EXPORTS\n  vkGetInstanceProcAddr\n  vk_icdGetInstanceProcAddr\n  vk_icdGetPhysicalDeviceProcAddr\n  vk_icdNegotiateLoaderICDInterfaceVersion\n')
    edit(V+'meson.build',("  link_depends : vulkan_icd_link_depends,\n","  link_depends : vulkan_icd_link_depends,\n  vs_module_defs : 'nxgpu.def',\n"))
exports()
def caches():      # Windows does not let programs read CTR_EL0 or clean by address; GPU buffers are write-combined, so nothing to clean
    p='src/util/cache_ops_aarch64.c'
    edit(p,("#if defined(__APPLE__)\n   /* Darwin does","#if defined(__APPLE__) || defined(_WIN32)\n   /* Darwin does"),
     ('   __asm volatile("dc cvac, %0" : : "r" (p) : "memory");\n','#ifndef _WIN32\n   __asm volatile("dc cvac, %0" : : "r" (p) : "memory");\n#endif\n'),
     ('   __asm volatile("dc civac, %0" : : "r" (p) : "memory");\n','#ifndef _WIN32\n   __asm volatile("dc civac, %0" : : "r" (p) : "memory");\n#endif\n'))
caches()
def window():      # VK_KHR_win32_surface through Mesa's plain GDI path (the picture is copied to the window by the CPU)
    edit(V+'meson.build',("if with_platform_macos\n  tu_wsi = true\nendif\n","if with_platform_macos or with_platform_windows\n  tu_wsi = true\nendif\n"))
    edit(V+'tu_wsi.h',("    defined(VK_USE_PLATFORM_DISPLAY_KHR)\n","    defined(VK_USE_PLATFORM_DISPLAY_KHR) || \\\n    defined(VK_USE_PLATFORM_WIN32_KHR)\n"))
    edit(V+'tu_wsi.cc',('#include "wsi_common_drm.h"\n','#ifndef _WIN32\n#include "wsi_common_drm.h"\n#endif\n'),
     ("{ .sw_device = false }","{ .sw_device = DETECT_OS_WINDOWS }"),
     ("   physical_device->wsi_device.supports_modifiers = true;\n","   physical_device->wsi_device.supports_modifiers = !DETECT_OS_WINDOWS;\n"))
    edit(V+'tu_device.cc',("#ifdef VK_USE_PLATFORM_XLIB_KHR\n   .KHR_xlib_surface ","#ifdef VK_USE_PLATFORM_WIN32_KHR\n   .KHR_win32_surface                   = true,\n#endif\n#ifdef VK_USE_PLATFORM_XLIB_KHR\n   .KHR_xlib_surface "))
window()
def ecfloat():     # ARM64EC: arm_neon.h (through intrin.h) already has a float16_t of its own
    p='src/compiler/nir/nir_constant_expressions.py'; t=open(p).read(); assert 'typedef float float16_t;' in t
    open(p,'w').write(t.replace('typedef float float16_t;','#define float16_t nir_float16_t\ntypedef float float16_t;'))
ecfloat()
def exact():       # with NX_DEFINED=<list of existing functions> the tables name only what exists, without weak symbols (ARM64EC)
    p='src/vulkan/util/vk_entrypoints_gen.py'; t=open(p).read()
    for a,b in (("\nTEMPLATE_H = ","\nNX = set(open(os.environ['NX_DEFINED']).read().split()) if os.environ.get('NX_DEFINED') else None\n\nTEMPLATE_H = "),
        ("    .${e.name} = ${p}_${e.name},\n","    .${e.name} = ${p + '_' + e.name if nx is None or p + '_' + e.name in nx else 'NULL'},\n"),
        ("    .${e.name} = ${tmpl_prefix}_${e.name}${v},\n","    .${e.name} = ${tmpl_prefix + '_' + e.name + v if nx is None or tmpl_prefix + '_' + e.name + v in nx else 'NULL'},\n"),
        ("        'gen_weak': args.gen_weak,\n","        'gen_weak': args.gen_weak and NX is None,\n        'nx': NX,\n"),
        ("#if !defined(_MSC_VER) && defined(VK_ENTRY_USE_WEAK)\n","#if !defined(_MSC_VER) && defined(VK_ENTRY_USE_WEAK) && !defined(__arm64ec__)\n")):
        assert t.count(a)==1,(a,t.count(a)); t=t.replace(a,b)
    open(p,'w').write(t)
exact()

if 'if (device->local_fd != -1)' not in open(V+'tu_device.cc').read():
    edit(V+'tu_device.cc',('   close(device->local_fd);','   if (device->local_fd != -1)\n      close(device->local_fd);'))      # Windows ends the program on close(-1)
def zerosize():     # a window of size 0 (minimised) gave a swapchain without memory and a crash in vkBindBufferMemory
    edit('src/vulkan/wsi/wsi_common_win32.cpp',("   assert(create_info->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);\n\n   const unsigned num_images = create_info->minImageCount;\n   struct wsi_win32_swapchain *chain;\n",
     "   assert(create_info->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);\n\n   VkSwapchainCreateInfoKHR nx_info = *create_info;\n   nx_info.imageExtent.width = MAX2(nx_info.imageExtent.width, 1u);\n   nx_info.imageExtent.height = MAX2(nx_info.imageExtent.height, 1u);\n   create_info = &nx_info;\n\n   const unsigned num_images = create_info->minImageCount;\n   struct wsi_win32_swapchain *chain;\n"))
zerosize()
