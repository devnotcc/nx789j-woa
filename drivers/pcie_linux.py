"""PHY bring-up in Linux qmp order with Linux tables. argv[1] = no-CSR reset offset(s) in GCC, comma separated."""
import sys
sys.path.insert(0, 'drivers')
from peek import run
from pcie_up import GCC, PARF, PHY, W, R, D, gpio, gpio_out, stage_power, show
import phy_linux

nocsr = [int(x, 16) for x in sys.argv[1].split(',')] if len(sys.argv) > 1 else [0x6C020]
show(stage_power(), run(stage_power()))
ops = gpio_out(102, 0) + [W(gpio(103), 7)]
ops += [W(GCC + 0x6B000, 1), D(1000), W(GCC + 0x6B000, 0), D(1000)]           # controller core reset (pcie-qcom)
ops += [W(PARF + 0x1000, 0x4), W(PARF + 0x0, 0x365E), W(PARF + 0x2C48, 0x80000000)]
ops += [W(GCC + 0x6C01C, 1)] + [W(GCC + n, 1) for n in nocsr] + [D(300), W(GCC + 0x6C01C, 0), D(1000)]
ops += [W(PHY + 0x440, 3)] + [W(PHY + o, v) for o, v in phy_linux.table()]
ops += [W(GCC + 0x6B080, 0), D(100)] + [W(GCC + n, 0) for n in nocsr] + [D(300)]
ops += [W(PHY + 0x400, 0), W(PHY + 0x444, 3), D(1200), R(PHY + 0x414), D(10000), R(PHY + 0x414), D(200000), R(PHY + 0x414), R(PHY + 0x410), R(PHY + 0x418)]
print(len(ops), 'ops; nocsr', [hex(n) for n in nocsr])
show(ops, run(ops))
