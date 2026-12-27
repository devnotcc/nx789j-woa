# Builds nxgpu_tables.h (GMU speed and bus tables) from this phone's cmd-db copy. Method: KGSL adreno_rpmh.c / adreno_gen8_rpmh.c.
import struct
d=open('C:/zte/woa-redmagic/live/wifi1/cmddb.bin','rb').read()
assert d[4:8]==bytes.fromhex('db30030c')
def ent(name):
    for s in range(8):
        sid,ho,do,n=struct.unpack_from('<4H',d,8+16*s)
        if not sid: continue
        for k in range(n):
            o=144+ho+24*k
            if d[o:o+8].rstrip(b'\0')==name.encode():
                a,l,of=struct.unpack_from('<IHH',d,o+16); return a,d[144+do+of:144+do+of+l]
    raise SystemExit('missing '+name)
def rail(n):
    a=ent(n)[1]; v=list(struct.unpack('<%dH'%(len(a)//2),a)); out=v[:1]
    for x in v[1:]:
        if not x: break
        out.append(x)
    return out
gfx,mx,cx,gmxc=map(rail,('gfx.lvl','mx.lvl','cx.lvl','gmxc.lvl'))
def first(r,l):
    for i,x in enumerate(r):
        if x>=l: return i
    raise SystemExit('level')
def arc(l,p,s):
    i=first(p,l); j=next((k for k,x in enumerate(s) if x>=p[i]),len(s)-1); return p[i]<<16|j<<8|i
# this phone's speeds (device tree qcom,gpu-pwrlevels-5, to 1200 MHz: what its own Android listed on 2026-10-03, gpu_available_frequencies), each with its
# voltage level. ANOTHER PHONE MAY HAVE A SLOWER CHIP: every one has the speeds to 900 MHz (gpu-pwrlevels-0), see MaxSpeed in live.inc
sp=[(0,0),(160000,0x32),(222000,0x34),(342000,0x38),(389000,0x3c),(443000,0x40),(525000,0x50),(607000,0x80),(660000,0x90),(734000,0xc0),(832000,0xe0),(900000,0x100),(967000,0x140),(1050000,0x1a0),(1100000,0x1c0),(1200000,0x1c4)]
# (never below 4: at 2 the memory network reports an error, 70023d GEM_NOC, and the phone resets within a minute of light 120 Hz drawing; 3 passed)
busof=[0,4,4,4,4,4,4,6,6,8,10,11,11,11,11,11]
for f,l in sp[1:]:
    for n,rl in(('gfx',gfx),):                       # mx ends below 1200 MHz's level; Linux takes its highest then (a6xx_gmu_rpmh_arc_index, clamp)
        if l>rl[-1]: raise SystemExit('%s lacks level %#x'%(n,l))
print('gfx',[hex(x) for x in gfx],'mx',[hex(x) for x in mx],'gmxc',[hex(x) for x in gmxc])
perf=[0,0,1,len(sp),3]
for k,(f,l) in enumerate(sp): perf+=[arc(l,gfx,gmxc) if k else 0, 0xffffffff if not k else 0x3ffff<<14&0xffffffff|(first(mx,l) if l<=mx[-1] else len(mx)-1)<<8|0xff, f]
gm=[(0,0),(500000,0x40),(650000,0x80)]
perf+=[len(gm),2]
for f,l in gm: perf+=[arc(l,cx,mx),f]
kb=[0,781250,2136718,5285156,6074218,6671875,8171875,10687500,12449218,14398437,16500000,18597656]
bcm=[('SH0',16),('MC0',4),('ACV',0)]
info=[]
for n,w in bcm:
    a,x=ent(n); u,wd,vcd,_=struct.unpack('<IHBB',x); info.append((a,u,wd,vcd,w))
cmd=lambda c,v,x,y: c<<30|v<<29|x<<14|y
bw=[0]*160; bw[1]=len(kb); bw[2]=1; bw[3]=3; bw[4]=1
bw[6]=ent('CN0')[0]; bw[12]=cmd(1,0,0,0); bw[18]=cmd(1,1,0,1)
for j,(a,u,wd,vcd,w) in enumerate(info):
    c=int(j==2 or vcd!=info[j+1][3]); bw[5]|=c<<j; bw[24+j]=a
    for i,k in enumerate(kb):
        if not k: v=cmd(c,0,0,0)
        elif not w: v=cmd(c,1,0,4 if k>=10687500 else 0)   # ACV: performance mode from there on
        else: x=min(max(k*wd//w*1000//u,1),0x3fff); v=cmd(c,1,x,x)
        bw[32+8*i+j]=v
def arr(n,v): return 'static const ULONG %s[%d] = {\n'%(n,len(v))+''.join('    '+' '.join('0x%08X,'%x for x in v[i:i+8])+'\n' for i in range(0,len(v),8))+'};\n'
open('nxgpu_tables.h','w',newline='\n').write('// Made by gen_tables.py, do not edit.\n'+arr('kPerf',perf)+arr('kBw',bw)+arr('kMHz',[f//1000 for f,l in sp])+arr('kBusOf',busof))
print('perf',[hex(x) for x in perf]); print('bw head',[hex(x) for x in bw[:27]])
for i in range(len(kb)): print('level',i,[hex(x) for x in bw[32+8*i:35+8*i]])
