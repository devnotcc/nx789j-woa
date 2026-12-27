# mdmp.py <dump> [module substrings]: the crashed thread's stack of a user mode minidump: every value that points into a wanted module
import struct,sys
b=open(sys.argv[1],'rb').read(); want=[x.lower() for x in sys.argv[2:]] or ['nx']
u=lambda f,o: struct.unpack_from('<'+f,b,o)
_,_,n,rva=u('4I',0); st={}
for i in range(n): t,s,r=u('3I',rva+12*i); st[t]=(s,r)
mods=[]; r=st[4][1]
for i in range(u('I',r)[0]):
    base,size,_,_,nm=u('QIIII',r+4+108*i); l=u('I',nm)[0]; mods.append((base,size,b[nm+4:nm+4+l].decode('utf-16le').split('\\')[-1]))
def w(a):
    for m in mods:
        if m[0]<=a<m[0]+m[1]: return m[2],a-m[0]
r=st[6][1]; tid=u('I',r)[0]; code,fl=u('II',r+8); addr=u('Q',r+24)[0]; ctxs,ctxr=u('II',r+160)
print('thread',tid,'code %x'%code,'at',w(addr),'info',[hex(x) for x in u('4Q',r+40)],'ctx size',ctxs)
r=st[3][1]
for i in range(u('I',r)[0]):
    t,_,_,_,teb,ss,sz,sr,cs,cr=u('IIIIQQIIII',r+4+48*i)
    if t!=tid: continue
    print('stack',hex(ss),hex(sz))
    for o in range(0,sz-7,8):
        v=u('Q',sr+o)[0]; m=w(v)
        if m and any(x in m[0].lower() for x in want): print('  %x: %s+0x%x'%(ss+o,m[0],m[1]))
