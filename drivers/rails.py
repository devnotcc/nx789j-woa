"""snapshot every ldo/smps VRM resource (apps RSC read): python rails.py out.txt"""
import sys, re, struct
sys.path.insert(0, 'drivers')
import rpmh, cmddb
from peek import run

def ops_for(addr):
    T = rpmh.TCS
    return [(1, rpmh.CMD_ENABLE, 0), (1, rpmh.IRQ_CLEAR, 1), (1, rpmh.MSGID, 8 | 256), (1, rpmh.ADDR, addr),
            (1, rpmh.CMD_ENABLE, 1), (1, rpmh.CONTROL, 0), (1, rpmh.CONTROL, 1 << 16),
            (1, rpmh.CONTROL, (1 << 16) | (1 << 24)), (2, 0, 1000), (0, rpmh.RESP, 0),
            (1, rpmh.CONTROL, 1 << 16), (1, rpmh.CONTROL, 0), (1, rpmh.CMD_ENABLE, 0), (1, rpmh.IRQ_CLEAR, 1)]

def multi(addrs):
    out = []
    for i in range(0, len(addrs), 16):
        chunk = addrs[i:i + 16]
        r = run([o for a in chunk for o in ops_for(a)])
        out += [r[14 * k + 9] for k in range(len(chunk))]
    return out

names = sorted(set(m.decode() for m in re.findall(rb'(?:ldo|smp)[a-z][0-9]{1,2}', cmddb.d)))
names = [n for n in names if cmddb.addr(n)]
vals = multi([cmddb.addr(n) + o for n in names for o in (0, 4, 8)])
with open(sys.argv[1], 'w') as f:
    for k, n in enumerate(names):
        v, e, m = vals[3 * k:3 * k + 3]
        f.write(f'{n:7s} v={v & 0x7fffffff:5d} en={e & 1} mode={m & 7} raw={v:08x} {e:08x}\n')
print(len(names), 'rails')
