"""From Windows (nxpeek): power the WLAN chip, bring PCIe0 up as pci-msm does (live/wifi_android/seq.txt),
train the link and read the chip's ID. usage: python pcie_link.py [all|status]
PHY ready = 0x1c06414 bit 6 CLEAR (0x86 is ready; earlier notes that called it stuck were wrong)."""
import re, sys
sys.path.insert(0, 'drivers')
from peek import run
import pcie_up as p
import rpmh
G, PARF, PHY, DM = p.GCC, p.PARF, p.PHY, p.DM
R, W, D = p.R, p.W, p.D
CONF = 0x40100000
MAP = [(0x81ff0000, 0x81ff3000, PARF), (0x81604000, 0x81606000, PHY),
       (0x813de000, 0x813df000, DM), (0x81641000, 0x81642000, DM + 0x1000)]

def recorded():
    """pci-msm's writes, translated to physical, split at PHY start / LTSSM enable."""
    phy, pre, post = [], [], []
    cur, on = phy, False
    for l in open('live/wifi_android/seq.txt'):
        m = re.match(r'\s*(-?\d+\.\d+) W (\w+)\[pci_msm_drv\] ([0-9a-f]{8}) = (0x[0-9a-f]+)', l)
        if not m: continue
        fn, a, v = m.group(2), int(m.group(3), 16), int(m.group(4), 16)
        if fn == 'msm_pcie_parf_cesta_config':
            on = True
            continue                       # CESTA clkreq mode: no sequencer under Windows, leave PARF 0x2c48 alone
        if fn in ('msm_pcie_config_sid', 'msm_pcie_cfg_bdf'): continue
        if fn == 'msm_pcie_oper_conf' and cur is post and a == 0x813de184: break
        if not on: continue
        phys = next((base + a - lo for lo, hi, base in MAP if lo <= a < hi), None)
        if phys is None: continue
        cur.append(W(phys, v))
        if phys == PHY + 0x444: cur = pre
        elif phys == PARF + 0x1B0: cur = post
    return phy, pre, post

def go(ops, label):
    out = []
    for i in range(0, len(ops), 120):
        out += run(ops[i:i + 120])
    print(f'-- {label} ({len(ops)} ops)')
    p.show(ops, out)
    return [o for (op, a, v), o in zip(ops, out) if op == 0]

RAILS = [('ldof2', 0x42100, 0x4b0, 7), ('ldof3', 0x40c00, 0x708, 7), ('smpd4', 0x40400, 0x36c, None), ('smpf5', 0x43900, 0x36c, None),
         ('smpg3', 0x40500, 0x744, None), ('smpi7', 0x40600, 0x520, None), ('ldok6', 0x40e00, 0x708, 7)]

def wlan_on(rails=True):
    for name, addr, mv, mode in RAILS if rails else []:
        before = (rpmh.one(addr)['resp'] & 0x1fff, rpmh.one(addr + 4)['resp'] & 1)
        res = [rpmh.one(addr, mv), rpmh.one(addr + 4, 1)] + ([rpmh.one(addr + 8, mode)] if mode else [])
        if any(not r['status'] & 0x10000 for r in res):
            raise SystemExit(f'{name}: supply request did not complete (channel stuck) - restart Windows')
        print(f'rail {name}: before {before[0]} mV en={before[1]}, now {rpmh.one(addr)["resp"] & 0x1fff} mV en={rpmh.one(addr + 4)["resp"] & 1}')
    # WCN reference clock (RPMh RF_CLK1 = clka1), as the wcn7861-pmu node on the working SM8750 tablet requests.
    # Write only: reading clk resources stuck the request slot before.
    if rails:
        r = rpmh.one(0x45000 + 4, 1)
        print('rf_clk1 (clka1) enable: status', hex(r['status']))
    go(p.gpio_out(102, 0) + [W(p.gpio(104), 3), W(p.gpio(202) + 4, 0), W(p.gpio(202), 0x241), W(p.gpio(202) + 4, 0)]
       + p.gpio_out(16, 0) + [D(200000), D(200000)] + p.gpio_out(16, 1) + [D(100000),
       R(p.gpio(103) + 4), R(p.gpio(18) + 4), R(p.gpio(19) + 4)], 'WLAN_EN high; CLKREQ103 / SW_CTRL18,19')

def ids():
    return [R(PARF + 0x1B0), R(DM + 0x80), R(DM + 0x728), R(DM + 0x72C), R(PHY + 0x414), R(DM + 0x0), R(DM + 0x18)]

if __name__ == '__main__':
    if sys.argv[1:] == ['status']:
        go(ids(), 'status'); sys.exit()
    phy, pre, post = recorded()
    print(len(phy), 'PHY-stage,', len(pre), 'pre-LTSSM,', len(post), 'post-LTSSM recorded writes')
    wlan_on(rails='norails' not in sys.argv)
    go([W(PARF + 0x1B0, 0)] + p.stage_power(), 'GDSC + clocks')
    go(p.gpio_out(102, 0) + [W(p.gpio(103), 7), W(G + 0x6B080, 0), W(G + 0x6B000, 1), W(G + 0x6C01C, 1), D(1000),
       W(G + 0x6C01C, 0), W(G + 0x6B000, 0), D(2000), R(PHY + 0x414)] + phy + [D(20000), R(PHY + 0x414)], 'PHY')
    cut = next(i for i, o in enumerate(pre) if o[1] == DM + 0x714) + 1
    go(pre[:cut] + p.gpio_out(102, 1) + [D(10000)] + pre[cut:] + [D(200000)] + ids(), 'PERST release + LTSSM')
    go(post + [W(DM + 0x18, 0x00010100), W(DM + 0x20, 0x43F04030), W(DM + 0x4, 0x00100007), W(DM + 0x1004, 0), W(DM + 0x1000, 4), W(DM + 0x1008, CONF), W(DM + 0x100C, 0), W(DM + 0x1010, CONF + 0xFFF),
       W(DM + 0x1014, 0x01000000), W(DM + 0x1018, 0), W(DM + 0x1004, 0x80000000), D(10000)] + ids(), 'RC config + iATU')
    st = go([R(DM + 0x72C)], 'link-up check')[0]
    if st & 0x10:
        go([R(CONF + o) for o in (0, 4, 8, 0x10, 0x14, 0x2C)], 'endpoint config space (bus 1)')
    else:
        print('link not up: endpoint config not read')
