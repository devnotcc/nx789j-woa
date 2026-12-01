import re, sys
sys.path.insert(0, 'drivers')
import pcie_up
D = 'live/wifi_android/'
def load(name, start):
    v = [int(m.group(1), 16) for m in re.finditer(r'value: 0x([0-9a-f]+)', open(D + name).read())]
    return {start + 4 * i: x for i, x in enumerate(v)}
phy = {**load('phy_lo.txt', 0), **load('phy_hi.txt', 0x800)}
parf = {**load('parf.txt', 0), **load('parf_1000.txt', 0x1000), **load('parf_2c40.txt', 0x2c40)}
if __name__ == '__main__':
    tbl = {o: v for o, v, _ in pcie_up.phy_table()}
    print('PHY table offsets that differ on working link:', [(hex(o), hex(tbl[o]), hex(phy[o])) for o in tbl if phy[o] != tbl[o]])
    extra = [(hex(o), hex(phy[o])) for o in sorted(phy) if o not in tbl and phy[o]]
    print(len(extra), 'nonzero non-table regs')
    print('pcs 0x400-0x480:', ' '.join(f'{o:x}={phy[o]:x}' for o in range(0x400, 0x480, 4) if phy[o]))
    print('parf:', ' '.join(f'{o:x}={v:x}' for o, v in sorted(parf.items()) if v))
