"""PHY bring-up with the pipe clock vote (GCC 0x52008 bit4) enabled only AFTER the PHY table, as stock/Linux do."""
import sys
sys.path.insert(0, 'drivers')
from peek import run
import pcie_up as p
G, PH, PARF = p.GCC, p.PHY, p.PARF
W, R, D = p.W, p.R, p.D

run(p.stage_power())
vote = run([R(G + 0x52008)])[0]
ops = p.stage_phy()
cut = next(i for i, o in enumerate(ops) if o[0] == 1 and o[1] == G + 0x6B000)     # first reset write
pre = ops[:cut] + [W(G + 0x52008, vote & ~0x10), W(G + 0x6B080, 0), D(100)]
body = ops[cut:]
end = max(i for i, o in enumerate(body) if o[0] == 1 and PH <= o[1] < PH + 0x2000) + 1
body = body[:end] + [D(1000), W(G + 0x52008, vote | 0x10), D(1000)]
tail = [R(G + 0x52008), R(G + 0x6B054), R(PH + 0x400), R(PH + 0x444), R(PH + 0x414), D(20000), R(PH + 0x414)]
o = pre + body + tail
print(len(o), 'ops')
p.show(o, run(o))
