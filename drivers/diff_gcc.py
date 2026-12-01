import sys
sys.path.insert(0, 'drivers')
from peek import run
andr = {}
for f in ['live/wifi_android/gcc_act.txt', 'live/wifi_android/android.txt']:
    for l in open(f):
        p = l.split()
        if len(p) == 2 and p[0].endswith(':'):
            try: a = int(p[0][:-1], 16)
            except ValueError: continue
            if f.endswith('gcc_act.txt') or a not in andr: andr[a] = int(p[1][:8], 16)
offs = sorted(andr)
ours = {}
for i in range(0, len(offs), 128):
    c = offs[i:i+128]
    ours.update(zip(c, run([(0, 0x100000 + o, 0) for o in c])))
for o in offs:
    if ours[o] != andr[o]: print(f'  gcc {o:05x} ours={ours[o]:08x} android={andr[o]:08x}')
