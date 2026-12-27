# WSL: shader cache on disk for our Windows builds of Mesa.  usage: python3 cache_port.py
import os,shutil
M=os.path.expanduser('~/wintc/mesa/src/'); G=os.path.dirname(os.path.abspath(__file__))
shutil.copy(G+'/nx_disk_cache.inc',M+'util/')
def patch(f,*rs):
    p=M+f; s=open(p).read()
    if 'nx cache' in s: print('already',f); return
    for a,b in rs:
        assert s.count(a)==1,(f,s.count(a),a); s=s.replace(a,b)
    open(p,'w').write(s); print('patched',f)
patch('util/disk_cache.h',('#include "util/detect_os.h"\n','#include "util/detect_os.h"\n#if DETECT_OS_WINDOWS && !defined(ENABLE_SHADER_CACHE)\n#define ENABLE_SHADER_CACHE   /* nx cache */\n#endif\n'))
s=open(M+'util/disk_cache.c').read()
patch('util/disk_cache.c',('#ifdef ENABLE_SHADER_CACHE','#include "util/detect_os.h"\n#if DETECT_OS_WINDOWS   /* nx cache */\n#include "nx_disk_cache.inc"\n#elif defined(ENABLE_SHADER_CACHE)'))
patch('gallium/drivers/zink/zink_screen.c',('   /* Hash in the Vulkan pipeline cache UUID to identify','#if DETECT_OS_WINDOWS   /* nx cache */\n   disk_cache_get_function_identifier((void *)disk_cache_init, &ctx);\n#endif\n   /* Hash in the Vulkan pipeline cache UUID to identify'))
for f in ('mesa/state_tracker/st_glsl_to_nir.cpp','mesa/main/shaderapi.c','mesa/main/arbprogram.c','gallium/drivers/zink/zink_screen.c'):    # they only see the switch through this
    p=M+f; s=open(p).read()
    if '// nx cache include' not in s: i=s.index('#include'); open(p,'w').write(s[:i]+'#include "util/disk_cache.h" // nx cache include\n'+s[i:]); print('include',f)
