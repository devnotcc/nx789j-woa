"""dump cmd-db (0x81c60000) once via nxpeek and list VRM resources"""
import sys, struct, os
sys.path.insert(0, 'drivers')
from peek import run
PATH = 'live/wifi1/cmddb.bin'
if not os.path.exists(PATH):
    data = b''
    for c in range(24):
        base = 0x81c60000 + c * 0x200
        data += struct.pack('<128I', *run([(0, base + 4 * i, 0) for i in range(128)]))
    open(PATH, 'wb').write(data)
d = open(PATH, 'rb').read()
def addr(name):
    i = d.find(name.encode().ljust(8, b'\0'))
    if i < 0: return None
    return struct.unpack_from('<I', d, i + 16)[0]
if __name__ == '__main__':
    for n in 'ldof1 ldog3 ldoi3 ldoi1 ldog1 ldod1 ldof2 ldof3 smpf5 smpd4 smpg3 smpi7 ldof4 ldoj3 ldom1 ldon3'.split():
        a = addr(n)
        print(n, hex(a) if a else '-')
