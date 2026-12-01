"""NX789J PCIe0 bring-up from Windows via nxpeek. usage: python pcie_up.py power|phy|link|status
Assumes nothing persists: run power, phy, link in order after each boot."""
import re, sys
from peek import run

GCC, PARF, PHY, TLMM = 0x00100000, 0x01C00000, 0x01C06000, 0x0F100000
DM = 0x40000000

def R(a): return (0, a, 0)
def W(a, v): return (1, a, v)
def D(us): return (2, 0, us)

def gpio(n): return TLMM + 0x1000 * n
def gpio_out(n, v): return [W(gpio(n) + 4, 2 if v else 0), W(gpio(n), (1 << 9) | (1 << 6)), W(gpio(n) + 4, 2 if v else 0)]

def phy_table():
    dts = open('dt/live.dts').read()
    start = dts.index('pcie@1c00000 {')
    m = re.search(r'qcom,phy-sequence = <([^>]*)>', dts[start:])
    v = [int(x, 16) for x in m.group(1).split()]
    return [tuple(v[i:i + 3]) for i in range(0, len(v) - 2, 3)]

def stage_power():
    return [W(GCC + 0x5214C, 0x2), D(2000),                                   # GDSC votes: pcie0 core + phy
            W(GCC + 0x52000, 0x00783D7F), W(GCC + 0x52008, 0x423C43FF), D(1000),  # clock votes
            W(0x0F204008, 0x1), D(1000),                                      # TCSR pcie0 clkref
            W(GCC + 0x6B06C, 0x00100001), W(GCC + 0x6B068, 0x1), D(500),      # phy rchng from XO 19.2 MHz, as on the working Android link
            R(GCC + 0x16000 * 0 + 0x6B008), R(GCC + 0x6C004), R(GCC + 0x6B068), R(0x0F204008)]

def stage_phy():
    ops = gpio_out(102, 0)                                                    # PERST# asserted
    ops += [W(GCC + 0x6B000, 1), W(GCC + 0x6C01C, 1), W(GCC + 0x6C020, 1), D(1000),          # core, PHY, PHY no-CSR resets (as Linux qmp)
            W(GCC + 0x6C01C, 0), W(GCC + 0x6B000, 0), W(GCC + 0x6C020, 0), D(5000)]
    ops += [W(GCC + 0x6B080, 0)                                                      # pipe clock source = PHY
           ]
    ops += [W(PARF + 0x1000, 0x4), R(PARF + 0x40), R(PARF + 0x2C48)]          # root complex mode
    ops += [W(PARF + 0x0, 0x365E), R(PARF + 0x0), R(PARF + 0x174), R(GCC + 0x6B080), R(GCC + 0x6C010)]  # as downstream pci-msm before PHY init
    ops += [W(PARF + 0x174, 0x13), W(PARF + 0x1A8, 0x80000014), W(PARF + 0x24, 0xC0000400), W(PARF + 0x20, 0x0),
            W(PARF + 0x28, 0x800), W(PARF + 0x224, 0x2020), W(PARF + 0x350, 0x40000000), W(PARF + 0x358, 0xFFFFFFFF),
            W(PARF + 0x35C, 0xFFFFFFFF), R(PARF + 0x174), R(PARF + 0x1A8), R(PARF + 0x350)]   # values seen on the working Android link
    ops += [W(gpio(103), 7)]                                                  # CLKREQ# pin to its PCIe function
    for off, val, delay in phy_table():
        ops.append(W(PHY + off, val))
        if delay: ops.append(D(delay))
    ops += [D(10000), R(PHY + 0x414), D(50000), R(PHY + 0x414)]               # bit 6 clear = PHY ready
    return ops

def status():
    return [R(GCC + 0x6B008), R(GCC + 0x6C004), R(GCC + 0x6B044), R(GCC + 0x6B054), R(GCC + 0x6B064),
            R(PARF + 0x0), R(PARF + 0x1B0), R(PARF + 0x2C48), R(PHY + 0x414)]

def show(ops, out, only_reads=True):
    for (op, a, v), o in zip(ops, out):
        if op == 0: print(f'{a:08x} = {o:08x}')
        elif not only_reads and op == 1: print(f'{a:08x} <- {v:08x} ({o:08x})')

if __name__ == '__main__':
    stage = sys.argv[1]
    ops = {'power': stage_power, 'phy': stage_phy, 'status': status}[stage]()
    print(len(ops), 'ops')
    assert len(ops) <= 512
    show(ops, run(ops))
