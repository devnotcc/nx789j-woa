"""Turn the saved Windows partition (win-used-sparse.img.zst + .ranges.txt) into a sparse image fh_loader accepts.
usage: zst_to_simg.py IN.zst RANGES.txt SHA256 [OUT.simg]     (no OUT = only print the plan)
Every 16 MiB window that touches a used NTFS range is stored RAW in full, others are DONT_CARE. Chunks <= 64 MiB.
While writing: checks the sha256 of the whole stream, each saved range, and that skipped windows are all zero.
Known: for the 2026-12-11 image it reports range 99 as different and exits 1. Only the very last byte differs (00 in the saved
file, 1A on the phone), inside the spare boot sector. Write 1A there and the range matches (done for the 12-26 kit)."""
import hashlib, struct, sys, time
from compression import zstd
src, rng, want = sys.argv[1:4]; dst = sys.argv[4] if len(sys.argv) > 4 else None
BS = 4096; W = 16 << 20; CAP = 64 << 20; TOTAL = 26214651 * BS
R = [(int(a) * BS, int(n) * BS, h) for a, n, h, *_ in (l.split() for l in open(rng))]
nwin = -(-TOTAL // W); used = bytearray(nwin)
used[0] = used[-1] = 1                       # boot sector, and the backup boot sector in the last cluster
for o, n, _ in R:
    for w in range(o // W, (o + n - 1) // W + 1): used[w] = 1
runs = []
for w in range(nwin):
    o = w * W; n = min(W, TOTAL - o)
    if runs and runs[-1][0] == used[w] and runs[-1][2] + n <= CAP: runs[-1][2] += n
    else: runs.append([used[w], o, n])
raw = sum(n for u, _, n in runs if u)
print(f'{len(R)} used ranges, {sum(n for _, n, _ in R)/2**30:.1f} GiB used -> {len(runs)} chunks, {raw/2**30:.1f} GiB raw of {TOTAL/2**30:.1f} GiB', flush=True)
if not dst: sys.exit()
t = time.time(); H = hashlib.sha256(); zero = bytes(1 << 20); bad = 0; ri = 0; rh = hashlib.sha256(); pos = 0; mark = 10 << 30
def ranges(buf, base):
    global ri, rh, bad
    while ri < len(R):
        o, n, h = R[ri]; a = max(o, base); z = min(o + n, base + len(buf))
        if a >= z: return
        rh.update(memoryview(buf)[a - base:z - base])
        if z < o + n: return
        bad += rh.hexdigest() != h; ri += 1; rh = hashlib.sha256()
with zstd.open(src, 'rb') as f, open(dst, 'xb') as out:
    out.write(struct.pack('<IHHHHIIII', 0xED26FF3A, 1, 0, 28, 12, BS, TOTAL // BS, len(runs), 0))
    for u, o, n in runs:
        out.write(struct.pack('<HHII', 0xCAC1 if u else 0xCAC3, 0, n // BS, 12 + n if u else 12)); left = n
        while left:
            b = f.read(min(left, 1 << 20)); assert b, 'short input'
            H.update(b)
            if u: out.write(b); ranges(b, pos)
            else: assert b == zero[:len(b)], f'data in a skipped window at {pos}'
            pos += len(b); left -= len(b)
        if pos >= mark: print(f'{pos/2**30:.0f} GiB, {time.time()-t:.0f}s', flush=True); mark += 20 << 30
    assert not f.read(1), 'input longer than the partition'
ok = H.hexdigest() == want and not bad and ri == len(R)
print('sha256', H.hexdigest(), 'MATCH' if H.hexdigest() == want else 'WRONG', f'| ranges OK {ri - bad}/{len(R)} | {time.time()-t:.0f}s'); sys.exit(0 if ok else 1)
