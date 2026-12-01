"""Replay pci-msm's own register writes (from live/wifi_android/trace.txt) under Android with Wi-Fi off."""
import re, sys
sys.path.insert(0, 'drivers')
import android_test as A
import pcie_up as p
G, PARF, PHY = p.GCC, p.PARF, p.PHY

def crm():
    """pcie_crm writes recorded just before Android's link start; 0x804020xx = crm_b at 0x1d03000"""
    ops = []
    for l in open('live/wifi_android/seq.txt'):
        m = re.match(r'\s*(-?\d+\.\d+) W (crm\w+)\[crm_v2\] ([0-9a-f]{8}) = (0x[0-9a-f]+)', l)
        if m and -0.05 < float(m.group(1)) <= 0.05:
            a = int(m.group(3), 16)
            ops.append((1, 0x1D01000 + a - 0x80402000, int(m.group(4), 16)))
    return ops

def recorded():
    ops, on = [], False
    for l in open('live/wifi_android/seq.txt'):
        m = re.match(r'\s*(-?\d+\.\d+) W (\w+)\[pci_msm_drv\] ([0-9a-f]{8}) = (0x[0-9a-f]+)', l)
        if not m: continue
        fn, a, v = m.group(2), int(m.group(3), 16), int(m.group(4), 16)
        if fn == 'msm_pcie_parf_cesta_config': on = True
        if not on: continue
        if 0x81ff0000 <= a < 0x81ff3000: ops.append((1, PARF + a - 0x81ff0000, v))
        elif 0x81604000 <= a < 0x81606000: ops.append((1, PHY + a - 0x81604000, v))
        if a == 0x81604444: break
    return ops

if __name__ == '__main__':
    rec = recorded()
    print(len(rec), 'recorded writes;', len([o for o in rec if o[1] < PHY]), 'to PARF')
    A.mod(A.safe(p.stage_power()))
    c = crm()
    print(len(c), 'crm writes', sorted({hex(o[2]) for o in c}), 'span', hex(min(o[1] for o in c)), hex(max(o[1] for o in c)))
    if '--crm' in sys.argv:
        A.mod([p.R(0x1D01000 + o) for o in (0, 4, 0xb0, 0x108, 0x374)])
        A.mod(c)
        A.mod([p.R(0x1D01000 + o) for o in (0, 4, 0xb0, 0x108, 0x374)])
    ops = p.gpio_out(102, 0) + [p.W(p.gpio(103), 7), p.W(G + 0x6B080, 0),
           p.W(G + 0x6B000, 1), p.W(G + 0x6C01C, 1), p.D(1000), p.W(G + 0x6C01C, 0), p.W(G + 0x6B000, 0), p.D(2000)]
    ops += rec + [p.D(20000), p.R(PHY + 0x414), p.D(200000), p.R(PHY + 0x414), p.R(PHY + 0x418), p.R(PARF + 0x2C48)]
    print(len(ops), 'ops')
    assert len(ops) <= 512
    A.mod(A.safe(ops))
