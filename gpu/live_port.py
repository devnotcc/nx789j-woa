# Adds the test switch to Turnip (Windows): if C:\ProgramData\nxd3d\nxvk.live exists when a program starts, it is read again every 0.3 s:
# words separated by spaces: TU_DEBUG names that may change at run time (sysmem gmem nolrz ...), algo:<autotuner>, flags:<number>, cb:0/1, id:<shader cache name>
import os
V=os.path.expanduser('~/wintc/mesa/src/freedreno/vulkan/')
def ed(f,prs):
    s=open(V+f).read()
    if 'nxvk.live' in s or 'nx_live' in s: print(f,'already done'); return
    for a,b in prs:
        assert s.count(a)==1,(f,s.count(a),a[:70]); s=s.replace(a,b)
    open(V+f,'w').write(s); print(f,'ok')
ed('tu_device.cc',[
('''   return disk_cache_get_function_identifier((void *) tu_device_get_build_id, ctx);
''','''   char live[256], *id;
   if (nx_live_read(live, sizeof(live)) && (id = strstr(live, "id:"))) {   /* tests: keep the shader cache over builds that don't change the compiler */
      _mesa_blake3_update(ctx, id, strcspn(id, " \\r\\n"));
      return true;
   }
   return disk_cache_get_function_identifier((void *) tu_device_get_build_id, ctx);
'''),
('''static bool
tu_device_get_build_id(blake3_hasher *ctx)
''','''#if DETECT_OS_WINDOWS
#include <windows.h>
#undef near
#undef far
static bool nx_live_read(char *b, unsigned n)
{
   HANDLE f = CreateFileA("C:\\\\ProgramData\\\\nxd3d\\\\nxvk.live", GENERIC_READ, 7, NULL, OPEN_EXISTING, 0, NULL);
   DWORD g = 0;
   if (f == INVALID_HANDLE_VALUE) return false;
   if (!ReadFile(f, b, n - 1, &g, NULL)) g = 0;
   CloseHandle(f); b[g] = 0;
   return g != 0;
}
extern "C" uint64_t nx_live_debug(const char *s);
static DWORD WINAPI nx_live_thread(void *p)
{
   struct tu_device *dev = (struct tu_device *) p; char b[256];
   for (;; Sleep(300)) {
      if (!nx_live_read(b, sizeof(b))) continue;
      nx_live_debug(b);
      const char *c = strstr(b, "cb:"); if (c) dev->instance->drirc.perf.allow_concurrent_binning = c[3] == '1';
      dev->autotune->nx_live(b);
   }
   return 0;
}
#else
static bool nx_live_read(char *b, unsigned n) { return false; }
#endif
static bool
tu_device_get_build_id(blake3_hasher *ctx)
'''),
('''   if (autotune_disable_preempt_optimize)
      device->autotune->disable_preempt_optimize();
''','''   if (autotune_disable_preempt_optimize)
      device->autotune->disable_preempt_optimize();
#if DETECT_OS_WINDOWS
   { char b[256]; if (nx_live_read(b, sizeof(b))) CloseHandle(CreateThread(NULL, 0, nx_live_thread, device, 0, NULL)); }   /* tests only: never ends */
#endif
''')])
ed('tu_util.cc',[('''static void
tu_env_deinit(void)
''','''extern "C" uint64_t nx_live_debug(const char *s);
extern "C" uint64_t nx_live_debug(const char *s)
{
   uint64_t f = parse_debug_string(s, tu_debug_options) & tu_runtime_debug_flags;
   tu_env.debug.store(f | tu_env.start_debug, std::memory_order_release);
   return f;
}

static void
tu_env_deinit(void)
''')])
ed('tu_autotune.h',[('''   ~tu_autotune();
''','''   ~tu_autotune();
   void nx_live(const char *s);
''')])
s=open(V+'tu_autotune.cc').read()
if 'nx_live' not in s:
    s+='''
void
tu_autotune::nx_live(const char *s)
{
   static const struct { const char *n; algorithm a; } t[] = {
      { "algo:bandwidth", algorithm::BANDWIDTH }, { "algo:profiled_imm", algorithm::PROFILED_IMM }, { "algo:profiled", algorithm::PROFILED },
      { "algo:prefer_sysmem", algorithm::PREFER_SYSMEM }, { "algo:prefer_gmem", algorithm::PREFER_GMEM },
   };
   const char *f = strstr(s, "flags:");
   uint8_t m = f ? (uint8_t) atoi(f + 6) & ((uint8_t) mod_flag::BIG_GMEM | (uint8_t) mod_flag::TUNE_SMALL) : 0;
   for (unsigned i = 0; i < ARRAY_SIZE(t); i++) {
      if (!strstr(s, t[i].n)) continue;
      config_t want(t[i].a, m), was;
      do was = active_config.load(); while (!active_config.compare_and_store(was, want));
      return;
   }
}
'''
    open(V+'tu_autotune.cc','w').write(s); print('tu_autotune.cc ok')
