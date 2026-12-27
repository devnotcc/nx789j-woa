# In ~/wintc/mesa: 32-bit OpenGL opens our Vulkan driver next to it (nxvk32.dll) and needs no Vulkan loader for 32-bit programs
p='src/gallium/drivers/zink/zink_screen.c'; s=open(p).read()
def r(a,b):
    global s
    if b in s: return
    assert s.count(a)==1,(s.count(a),a[:80]); s=s.replace(a,b)
r('''   screen->loader_lib = util_dl_open(VK_LIBNAME);
''','''#if DETECT_OS_WINDOWS && defined(__i386__)
   {
      static const char here;
      char file[MAX_PATH], *end;
      HMODULE me = NULL;
      GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, &here, &me);
      DWORD n = GetModuleFileNameA(me, file, sizeof(file));
      if (n && n < sizeof(file) - 12 && (end = strrchr(file, '\\\\'))) {
         strcpy(end + 1, "nxvk32.dll");
         screen->loader_lib = util_dl_open(file);
      }
   }
   if (!screen->loader_lib)
#endif
   screen->loader_lib = util_dl_open(VK_LIBNAME);
''')
r('''   screen->vk_GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)util_dl_get_proc_address(screen->loader_lib, "vkGetDeviceProcAddr");
   if (!screen->vk_GetInstanceProcAddr ||
       !screen->vk_GetDeviceProcAddr) {
''','''   screen->vk_GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)util_dl_get_proc_address(screen->loader_lib, "vkGetDeviceProcAddr");
   if (!screen->vk_GetInstanceProcAddr
#if !(DETECT_OS_WINDOWS && defined(__i386__))
       || !screen->vk_GetDeviceProcAddr
#endif
       ) {
''')
r('''      goto fail;
   }
   instance_refcount++;''','''      goto fail;
   }
   instance_refcount++;''') if 0 else None
a='''      simple_mtx_unlock(&instance_lock);
      goto fail;
   }
'''
b=a+'''   if (!screen->vk_GetDeviceProcAddr)
      screen->vk_GetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)screen->vk_GetInstanceProcAddr(instance, "vkGetDeviceProcAddr");
'''
r(a,b)
r('#include "util/u_dl.h"\n','#include "util/u_dl.h"\n#if defined(_WIN32) && defined(__i386__)\n#include <windows.h>\n#endif\n')
open(p,'w').write(s)
