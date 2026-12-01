import sys
sys.path.insert(0, 'drivers')
from peek import run
from android_phy import phy, parf
def readall(base, offs):
    out = {}
    offs = sorted(offs)
    for i in range(0, len(offs), 128):
        chunk = offs[i:i+128]
        for o, v in zip(chunk, run([(0, base + o, 0) for o in chunk])):
            out[o] = v
    return out
ours = readall(0x01C06000, phy)
d = [o for o in phy if ours[o] != phy[o]]
print(len(d), 'of', len(phy), 'PHY regs differ')
for o in sorted(d): print(f'  {o:04x} ours={ours[o]:x} android={phy[o]:x}')
ourp = readall(0x01C00000, parf)
print('PARF differs:', ' '.join(f'{o:x}:{ourp[o]:x}/{parf[o]:x}' for o in sorted(parf) if ourp[o] != parf[o]))
