# Builds nxgpu_core.h: the 3D core's set-up list, taken from the iOS port's source that ran on this phone (phase_core_start).
import re
regs=dict((m[1],int(m[2],16)) for m in re.finditer(r'define G8_(\w+)\s+(0x[0-9a-f]+)\s*$',open('.regs.tmp').read(),re.M))
src=open('.core.tmp').read()
ev=lambda e:eval(re.sub(r'(0x[0-9a-fA-F]+|\b\d+)(ull|u|U)?\b',r'\1',e))
non=[]
for m in re.finditer(r'\{ G8_(\w+), ([^{}]+?), ((?:B\(PIPE_\w+\)(?: \| )?)+) \},',src):
    non.append((m[1],ev(m[2])&0xffffffff,re.findall(r'PIPE_(\w+)',m[3])))
P={'NONE':0,'BR':1,'BV':2,'DDE_BV':7}
AP=regs['CP_APERTURE_CNTL_HOST']; out=[]
w=lambda r,v,c='': out.append((regs[r] if isinstance(r,str) else r,v&0xffffffff,c or r))
def w64(r,v): w(regs[r],v,r); w(regs[r]+1,v>>32,r+'+1')
ap=lambda p: out.append((AP,P[p]<<12,'pipe '+p))
G=0x4000000; T=0x1fffffffff000
ap('NONE'); w('GBIF_HALT',0); w('RBBM_GBIF_HALT',0); w('RBBM_SECVID_TSB_CNTL',0); w64('RBBM_SECVID_TSB_TRUSTED_BASE',0)
w('RBBM_SECVID_TSB_TRUSTED_SIZE',0); w('RBBM_PERFCTR_GPU_BUSY_MASKED',0xffffffff)
w64('UCHE_CCHE_GC_GMEM_RANGE_MIN',G); w64('SP_HLSQ_GC_GMEM_RANGE_MIN',G)
for r in('UCHE_TRAP_BASE','UCHE_WRITE_THRU_BASE','UCHE_CCHE_TRAP_BASE','UCHE_CCHE_WRITE_THRU_BASE'): w64(r,T)
w('RBBM_PERFCTR_CNTL',1); w('RBBM_SLICE_PERFCTR_CNTL',1); w(0x8d0,1,'CP_PERFCTR_CP_SEL(0)'); w('UCHE_CLIENT_PF',0x81)
for p in P:
    ap(p)
    for r,v,ps in non:
        if p in ps: w(r,v)
ap('NONE'); w('RBBM_INTERFACE_HANG_INT_CNTL',1<<30|0xcfffff); w('RBBM_SLICE_INTERFACE_HANG_INT_CNTL',1<<30)
ap('BV'); w('GRAS_NC_MODE_CNTL',3<<5)
ap('BR'); w('GRAS_NC_MODE_CNTL',3<<5); w('RB_CCU_NC_MODE_CNTL',3<<1); w('RB_CMP_NC_MODE_CNTL',4<<15|6)
ap('NONE'); w('SP_NC_MODE_CNTL',2<<4|3<<1); w('TPL1_NC_MODE_CNTL',3<<1)
ap('BR'); w('RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE',1)
for p in('BR','BV','DDE_BV'): ap(p); w('CP_APRIV_CNTL_PIPE',0x6f if p=='BR' else 0x0f)
ap('NONE'); w64('CP_SQE_INSTR_BASE',0x01100000); w64('CP_AQE_INSTR_BASE_0',0x01200000); w64('CP_RB_BASE',0x01000000)
w('CP_RB_CNTL',12|2<<8); w64('CP_RB_RPTR_ADDR',0x01300000); w64('CP_RB_RPTR_ADDR_BV',0x01300040)
want=len(re.findall(r'\{ G8_',src[:src.index('GMEM_PROTECT')])); assert len(non)==want,(len(non),want)
def fnv(f):
    h=0xCBF29CE484222325
    d=open('C:/zte/woa-redmagic/live/gpufw/'+f,'rb').read()
    for b in d: h=(h^b)*0x100000001B3&(1<<64)-1
    return len(d),h
s='// Made by gen_core.py, do not edit. Register word, value.\nstatic const struct { ULONG reg, val; } kCore[%d] = {\n'%len(out)
s+=''.join('    { 0x%05X, 0x%08X },   // %s\n'%x for x in out)+'};\n'
for n,f in(('SQE','gen80000_sqe.fw'),('AQE','gen80000_aqe.fw'),('ZAP','gen80000_zap.mbn')):
    l,h=fnv(f); s+='#define %s_SIZE %d\n#define %s_FNV 0x%016XULL\n'%(n,l,n,h)
open('nxgpu_core.h','w',newline='\n').write(s); print(s[-900:]); print(len(out),'writes',len(non),'list entries')
