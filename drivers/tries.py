import sys
sys.path.insert(0, 'drivers')
from peek import run
import pcie_up as p, rpmh, cmddb
G, PH = p.GCC, p.PHY

def status():
    r = run([(2, 0, 200000), (0, PH + 0x414, 0), (0, PH + 0x418, 0)])
    return f'414={r[1]:x} 418={r[2]:x}'

def phy(ops=None):
    run(ops or p.stage_phy())
    return status()

def restart():   # SW reset toggle without reprogramming
    run([(1, PH + 0x444, 0), (1, PH + 0x400, 1), (2, 0, 1000), (1, PH + 0x400, 0), (1, PH + 0x444, 3)])
    return status()

run(p.stage_power())
run([(1, p.gpio(110 - 94), 0x200), (1, p.gpio(16) + 4, 2)])          # WLAN_EN high (chip supplies voted below)
for n, v in [(0x40400, 0x36c), (0x43900, 0x36c), (0x40500, 0x744), (0x40600, 0x520), (0x40e00, 0x708)]:
    rpmh.one(n, v); rpmh.one(n + 4, 1)
print('baseline        ', phy(), flush=True)

for name, lvl in [('cx.lvl', 6), ('mx.lvl', 6), ('mxc.lvl', 6), ('lcx.lvl', 3), ('lmx.lvl', 3)]:
    a = cmddb.addr(name); before = rpmh.one(a)['resp']; rpmh.one(a, max(lvl, before & 0xf))
    print(f'  vote {name} {before & 0xf} -> {rpmh.one(a)["resp"] & 0xf}')
print('higher corners  ', phy(), flush=True)

b = run([(0, G + 0x52010, 0), (0, G + 0x52020, 0)])
run([(1, G + 0x52010, b[0] & ~0x10000), (1, G + 0x52020, b[1] & ~0x10)])
print('android gcc bits', phy(), flush=True)
run([(1, G + 0x52010, b[0]), (1, G + 0x52020, b[1])])

ops = p.stage_phy()
nocore = [o for o in ops if not (o[0] == 1 and o[1] == G + 0x6B000)]
print('no core reset   ', phy(nocore), flush=True)

late = [o for o in ops if not (o[0] == 1 and o[1] == G + 0x6B080)]
run([(1, G + 0x6B080, 2)])
run(late); run([(1, G + 0x6B080, 0)])
print('pipe mux late   ', status(), flush=True)

noreset = [o for o in ops if not (o[0] == 1 and o[1] in (G + 0x6B000, G + 0x6C01C, G + 0x6C020))]
print('no resets at all', phy(noreset), flush=True)
print('restart only    ', restart(), flush=True)
