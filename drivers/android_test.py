"""Run the same PCIe0 PHY bring-up under Android (Wi-Fi off) through nxpeek_mod.ko. usage: python android_test.py status|run"""
import subprocess, sys, os, re
sys.path.insert(0, 'drivers')
import pcie_up as p
G = p.GCC
ENV = dict(os.environ, MSYS_NO_PATHCONV='1')

def sh(cmd, t=60):
    return subprocess.run(['adb', 'shell', f"su -mm -c '{cmd}'"], capture_output=True, text=True, env=ENV, timeout=t).stdout

def safe(ops):
    """shared GCC vote registers: only touch PCIe0's bits"""
    out = []
    for op, a, v in ops:
        if op == 1 and a == G + 0x5214C: out.append((4, a, 0x5))
        elif op == 1 and a == G + 0x52000: out.append((3, a, 0x00581800))
        elif op == 1 and a == G + 0x52008: out.append((3, a, 0x7F))
        else: out.append((op, a, v))
    return out

def mod(ops):
    arg = ','.join(str(x) for o in ops for x in o)
    sh(f'dmesg -C; insmod /data/local/tmp/nxwoa/nxpeek_mod.ko ops={arg}; true', 90)
    log = sh('dmesg | grep nxpeek')
    for a, v in re.findall(r'nxpeek R ([0-9a-f]{8}) ([0-9a-f]{8})', log):
        print(f'{a} = {v}')
    if 'nxpeek done' not in log: print('module did not run:', sh('dmesg | tail -5'))

if __name__ == '__main__':
    if sys.argv[1] == 'status':
        mod([p.R(G + 0x5214C), p.R(G + 0x52000), p.R(G + 0x52008), p.R(G + 0x6B004), p.R(G + 0x6C000)])
    else:
        mod(safe(p.stage_power()))
        mod(safe(p.stage_phy() + [p.D(200000), p.R(p.PHY + 0x414), p.R(p.PHY + 0x418), p.R(p.PHY + 0x400), p.R(p.PHY + 0x444)]))
