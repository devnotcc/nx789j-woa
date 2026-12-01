"""Android, Wi-Fi off: replay pci-msm's writes and watch PHY 0x414 before/after start (ready = bit 6 clear)."""
import sys
sys.path.insert(0, 'drivers')
import android_test as A, android_replay as R, pcie_up as p
G, PARF, PHY = p.GCC, p.PARF, p.PHY
rec = R.recorded()
start = next(i for i, o in enumerate(rec) if o[1] == PHY + 0x444)
reset = [p.W(p.gpio(103), 7), p.W(G + 0x6B080, 0), p.W(G + 0x6B000, 1), p.W(G + 0x6C01C, 1), p.D(1000),
         p.W(G + 0x6C01C, 0), p.W(G + 0x6B000, 0), p.D(2000)]
A.mod(A.safe(p.stage_power()))
ops = p.gpio_out(102, 0) + reset + rec[:start] + [p.R(PHY + 0x414)] + rec[start:] + [p.D(20000), p.R(PHY + 0x414)]
print('reads: before PHY start, then after')
A.mod(A.safe(ops))
