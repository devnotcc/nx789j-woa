# kmini.py <kernel minidump>: bug check, crashed thread's pc/lr and every return address on its stack, as module+offset (ARM64)
import struct,sys
b=open(sys.argv[1],'rb').read(); u=lambda f,o: struct.unpack_from('<'+f,b,o)
assert b[:8]==b'PAGEDU64'
print('bugcheck %x'%u('I',0x38)[0],[hex(x) for x in u('4Q',0x40)])
T=0x2000; h=u('31I',T)          # TRIAGE_DUMP64
names='ServicePackBuild SizeOfDump ValidOffset ContextOffset ExceptionOffset MmOffset UnloadedDriversOffset PrcbOffset ProcessOffset ThreadOffset CallStackOffset SizeOfCallStack DriverListOffset DriverCount StringPoolOffset StringPoolSize BrokenDriverOffset TriageOptions'.split()
d=dict(zip(names,h)); top=u('Q',T+4*18)[0]
mods=[]; o=d['DriverListOffset']
step=0
for sz in (0x88,0x90,0x98,0xa0,0xa8,0xb0,0xb8,0xc0):
    ok=0
    for i in range(min(8,d['DriverCount'])):
        nm=u('I',o+i*sz)[0]
        if 0<nm<len(b)-4 and 0<u('I',nm)[0]<60: ok+=1
    if ok>=min(8,d['DriverCount']): step=sz; break
for i in range(d['DriverCount']):
    e=o+i*step; nm=u('I',e)[0]; l=u('I',nm)[0]; n=b[nm+4:nm+4+2*l].decode('utf-16le','replace')
    base=u('Q',e+8+0x30)[0]; size=u('I',e+8+0x40)[0]; mods.append((base,size,n))
def w(a):
    a&=0xffffffffffff; a|=0xffff000000000000
    for m in mods:
        if m[0]<=a<m[0]+m[1]: return '%s+%x'%(m[2],a-m[0])
c=d['ContextOffset']; x=u('31Q',c+8); sp,pc=u('2Q',c+0x100)
print('bugcheck values in modules:',[w(v) for v in u('4Q',0x40)])
print('modules',len(mods),'pc',w(pc),hex(pc),'lr',w(x[30]),'sp',hex(sp)); print('x0-7',[hex(v) for v in x[:8]])
e=d['ExceptionOffset']; print('exception %x at %s'%(u('I',e)[0],w(u('Q',e+16)[0])))
s=d['CallStackOffset']; out=[]
for i in range(0,d['SizeOfCallStack']-7,8):
    r=w(u('Q',s+i)[0])
    if r: out.append('%x:%s'%(i,r))
print('\n'.join(out[:int(sys.argv[2]) if len(sys.argv)>2 else 45]))
