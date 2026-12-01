#!/usr/bin/env python3
"""Raw (sparse file) -> Android sparse image with COARSE chunks, so fh_loader's XML table does not overflow
(img2simg's 4K-exact chunking gave 11350 chunks for win.img -> 'Too many XML files in XMLStringTable').
  coarse_simg.py <in.raw> <out.simg> [window_MiB=16]
A window that contains any data (SEEK_DATA) is stored RAW in full; all-hole windows become DONT_CARE."""
import os, struct, sys
src, dst = sys.argv[1:3]; W = int(sys.argv[3] if len(sys.argv) > 3 else 16) << 20; BS = 4096
CAP = 64 << 20   # fh_loader: keep every chunk small (1 GiB chunks -> "3 XML tags" + read errors)
fd = os.open(src, os.O_RDONLY); size = os.fstat(fd).st_size; assert size % BS == 0
def has_data(o):
    try: return os.lseek(fd, o, os.SEEK_DATA) < min(o + W, size)
    except OSError: return False
runs = []  # (is_data, offset, length)
o = 0
while o < size:
    n = min(W, size - o); d = has_data(o)
    if runs and runs[-1][0] == d and runs[-1][2] + n <= CAP: runs[-1][2] += n   # chunk size field is 32-bit
    else: runs.append([d, o, n])
    o += n
out = open(dst, "wb")
out.write(struct.pack("<IHHHHIIII", 0xED26FF3A, 1, 0, 28, 12, BS, size // BS, len(runs), 0))
written = 0
for d, off, n in runs:
    if d:
        out.write(struct.pack("<HHII", 0xCAC1, 0, n // BS, 12 + n))
        os.lseek(fd, off, os.SEEK_SET); left = n
        while left:
            b = os.read(fd, min(left, 64 << 20)); out.write(b); left -= len(b)
        written += n
    else:
        out.write(struct.pack("<HHII", 0xCAC3, 0, n // BS, 12))
out.close()
print(f"{len(runs)} chunks ({sum(r[0] for r in runs)} raw), {written / 2**30:.2f} GiB data of {size / 2**30:.1f} GiB -> {dst}")
