# vmfill.py <exe>: bench only - the whole code section is free of ordered accesses
import struct,sys
p=sys.argv[1]; d=bytearray(open(p,'rb').read()); o=struct.unpack_from('<I',d,0x3c)[0]; n=struct.unpack_from('<H',d,o+6)[0]; z=struct.unpack_from('<H',d,o+20)[0]
S={}; 
for i in range(n):
    a=o+24+z+40*i; nm=bytes(d[a:a+8]).rstrip(b'\0').decode(); S[nm]=struct.unpack_from('<IIII',d,a+8)
vs,va,rs,ro=S['.nxvm']; tv,ta,_,_=S['.text']
struct.pack_into('<IHHIIII',d,ro,0x18,0x8002,0x8002,va+0x40,0,va+0x40,8); struct.pack_into('<II',d,ro+0x40,ta,tv); open(p,'wb').write(d); print('range',hex(ta),hex(tv))
