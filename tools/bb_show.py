"""Shows a black box saved by dump_reset_serial.py.  usage: bb_show.py [file] [n register accesses]"""
import sys, struct, glob, os
f = sys.argv[1] if len(sys.argv) > 1 else max(glob.glob(r'C:\zte\woa-redmagic\live\bb\*.bin'), key=os.path.getmtime)
n = int(sys.argv[2]) if len(sys.argv) > 2 else 40
b = open(f, 'rb').read(); g = struct.unpack_from('<4096I', b, 0); d = struct.unpack_from('<64I', b, 0x4000)
print(f, 'magic', hex(g[0]), hex(d[0]))
last = max([x for x in (g[4], g[11], d[2]) if x] or [0]); rel = lambda v: f'{(v - last) / 1000:.1f} ms' if v else '-'
print(f'mark {g[2]} at {rel(g[3])} | watch loop {rel(g[4])}, got lock {rel(g[11])} | kill why {g[5]} step {g[6]} from {rel(g[12])} to {rel(g[13])}, done then {g[8]}, last job {g[7]}')
print(f'power up step {g[14]} from {rel(g[15])} to {rel(g[16])} | take step {g[10]} from {rel(g[17])} to {rel(g[18])}')
print(f'display timer {rel(d[2])} step {d[3]}, last picture sent {rel(d[4])}')
w = struct.unpack_from('<8I', b, 0xD000)
if w[0] == 0x3342584E: print(f'watchdog: last pet {rel(w[1])} (pet {w[2]}, {w[3]} times late), last round {rel(w[4])} step {w[5]}, work item ran {rel(w[6])}')
if os.path.exists(f + '.why.txt'): print(open(f + '.why.txt').read()[:900])
e = [g[64 + 4 * (i & 511):68 + 4 * (i & 511)] for i in range(g[1] - n + 1, g[1] + 1)]
for a, v, t, c in e: print(f'  {rel(t):>12} cpu{c} {"W" if a & 1 else "R"} {a & ~1:08x} {v:08x}')
m = sorted((struct.unpack_from('<4I', b, 0xC100 + 16 * i) for i in range(128)), key=lambda x: x[3] >> 8)
print(' display registers:')
for a, v, t, c in m[-40:]: print(f'  {rel(t):>12} cpu{c & 255} {"W" if a & 1 else "R"} {a & ~1:06x} {v:08x}')
j = sorted([g[0x900 + 4 * i:0x904 + 4 * i] for i in range(128)], key=lambda x: x[0])[-12:]
for fe, w, t, r in j: print(f'  job {fe} program {w >> 16} buffers {w & 0xffff} at {rel(t)} ring {r}')
t = b[0x4100:0xC100]; at = d[1] % 0x8000; t = (t[at:] + t[:at]) if d[1] > 0x8000 else t[:at]
print('\n'.join(t.decode('latin1').split('\n')[-30:]))
