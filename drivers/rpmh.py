"""RPMh requests from Windows through the apps RSC (drv-2), active TCS 0, via nxpeek. RSC v3.
usage: python rpmh.py read ADDR...   |   python rpmh.py write ADDR=VAL...     (hex)
VRM resource (address from cmddb.py): +0 voltage in mV, +4 enable, +8 mode."""
import sys
sys.path.insert(0, 'drivers')
from peek import run

TCS = 0x16520000 + 0xD00             # drv-2 + tcs-offset; TCS 0 (TCS 1 completes but always reads back 0)
IRQ_STATUS, IRQ_CLEAR, CONTROL, CMD_ENABLE = TCS + 4, TCS + 8, TCS + 0x24, TCS + 0x2C
MSGID, ADDR, DATA, STATUS, RESP = TCS + 0x34, TCS + 0x38, TCS + 0x3C, TCS + 0x40, TCS + 0x44

def one(addr, data=None):
    if 0x40000 <= addr < 0x50000 and addr & 0xF not in (0, 4, 8):
        raise ValueError('regulators only have +0, +4 and +8: any other offset is never answered and blocks all requests until a restart')
    write = data is not None
    msg = 8 | (1 << 8) | ((1 << 16) if write else 0)
    ops = [(0, CMD_ENABLE, 0), (0, CONTROL, 0),
           (1, CMD_ENABLE, 0), (1, IRQ_CLEAR, 1),
           (1, MSGID, msg), (1, ADDR, addr), (1, DATA, data or 0), (1, CMD_ENABLE, 1),
           (1, CONTROL, 0), (1, CONTROL, 1 << 16), (1, CONTROL, (1 << 16) | (1 << 24)),
           (2, 0, 2000),
           (0, STATUS, 0), (0, RESP, 0), (0, IRQ_STATUS, 0),
           (1, CONTROL, 1 << 16), (1, CONTROL, 0), (1, CMD_ENABLE, 0), (1, IRQ_CLEAR, 1)]
    out = run(ops)
    return {'busy_before': out[0] | out[1], 'status': out[12], 'resp': out[13], 'irq': out[14]}

if __name__ == '__main__':
    for a in sys.argv[2:]:
        if sys.argv[1] == 'read':
            r = one(int(a, 16))
            print(f"{a}: resp={r['resp']:08x} status={r['status']:08x} irq={r['irq']:x} prior={r['busy_before']:x}")
        else:
            addr, val = a.split('=')
            r = one(int(addr, 16), int(val, 16))
            print(f"{addr} <- {val}: status={r['status']:08x} irq={r['irq']:x} prior={r['busy_before']:x}")
