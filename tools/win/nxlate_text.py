# usage: nxlate_text.py <minidump>  -> the report nxlate put into the dump (secondary data, after its GUID)
import sys, struct, uuid
b = open(sys.argv[1], 'rb').read()
g = struct.pack('<IHH', 0x4e58c0de, 0x7e11, 0x4a7e) + b'NXLATE01'
i = b.find(g)
if i < 0: sys.exit('no nxlate data in the dump')
j = b.find(b'====', i)
t = b[j:] if j >= 0 else b[i:i + 200]
k = t.find(b'\0'); sys.stdout.write(t[:k if k > 0 else None].decode('latin1').replace('\r', ''))
