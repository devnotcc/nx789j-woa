"""Decode nxpeach ScanDiagText (registry REG_MULTI_SZ dump, .txt) with wifi/fw/peach/Data20.msc -> .dec lines.
usage: python fwdiag_dec.py diag.txt [Data20.msc] > diag.dec"""
import re, sys, os
here = os.path.dirname(os.path.abspath(__file__))
msc = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, '..', '..', 'wifi', 'fw', 'peach', 'Data20.msc')
d = {}
for ln in open(msc, encoding='utf-8', errors='replace'):
    p = ln.rstrip('\n').split(',', 2)
    if len(p) == 3 and p[0].isdigit():
        d[int(p[0])] = p[2]
txt = open(sys.argv[1], encoding='utf-8', errors='replace').read()
rec = re.compile(r't=([0-9a-fA-F]+) type=\d+ module=\S+ id=(\d+) level=\d+ vdev=\d+ bytes=\d+((?: [0-9a-fA-F]+)*)')
for m in rec.finditer(txt):
    t, i, args = m.group(1), int(m.group(2)), [int(a, 16) for a in m.group(3).split()]
    f = d.get(i)
    if not f:
        print(f't={t} {i} ? {" ".join(hex(a) for a in args)}'); continue
    fm = re.match(r'\[ (\S+) : \d+ \] (.*)', f)
    src, msg = (fm.group(1), fm.group(2)) if fm else ('?', f)
    it = iter(args)
    def sub(mo):
        try: v = next(it)
        except StopIteration: return mo.group(0)
        c = mo.group(0)[-1]
        if c in 'di': return str(v - (1 << 32) if v & 0x80000000 else v)
        if c in 'xX': return format(v, 'x')
        if c == 'u': return str(v)
        if c == 'c': return chr(v & 0xff)
        return hex(v)
    msg = re.sub(r'%[-#0-9.l]*[diuxXcsp]', sub, msg).rstrip()
    print(f't={t} {i} {src} | {msg}')
