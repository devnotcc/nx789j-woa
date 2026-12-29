"""Storage watcher's part of a black box.  usage: bb_ufs.py [file]"""
import sys, struct, glob, os
f = sys.argv[1] if len(sys.argv) > 1 else max(glob.glob(r'C:\zte\woa-redmagic\live\bb\*.bin'), key=os.path.getmtime)
w = struct.unpack_from('<1024I', open(f, 'rb').read(), 0xE000); K = {0: '-', 1: 'INTERRUPT LOST', 2: 'done, not told', 3: 'NO ANSWER from the chip'}
print(f, 'magic', hex(w[0]), '| stalls', w[1], 'longest', w[3], 'ms mended', w[4]); last = w[2]; rel = lambda v: f'{((v - last + 2**31) % 2**32 - 2**31) / 1e6:8.1f} s'
for i in range(min(w[1], 32)): e = w[0x40 + 8 * i:0x48 + 8 * i]; print('  stall', rel(e[0]), K.get(e[1]), 'IS %x IE %x HCS %x open %08x done %08x' % e[2:7], 'soc', e[7] / 10)
t = sorted((w[0x140 + 8 * i:0x148 + 8 * i] for i in range(88) if w[0x140 + 8 * i]), key=lambda e: (e[0] - last + 2**31) % 2**32)
for e in t[-int(sys.argv[2]) if len(sys.argv) > 2 else -45:]: print(' ', rel(e[0]), 'soc', e[1] / 10, 'open %08x done %08x IS %x HCS %x' % e[2:6], f'levels {e[6] & 255}/{e[6] >> 8} waited {e[7]} ms')
