#!/usr/bin/env python3
"""Minimal dynamic-VHDX -> sparse raw converter (qemu-img rejects 4K-logical-sector VHDX: 'Operation not supported').
  vhdx2raw.py <in.vhdx> <out.raw>
Reads the region table -> BAT + metadata (block size, logical sector size, virtual size), copies every
PAYLOAD_BLOCK_FULLY_PRESENT block, leaves everything else as holes (zeros). Refuses PARTIALLY_PRESENT (differencing)."""
import struct, sys, uuid
src, dst = sys.argv[1:]
f = open(src, "rb")
assert f.read(8) == b"vhdxfile", "not a VHDX"
BAT_G = uuid.UUID("2DC27766-F623-4200-9D64-115E9BFD4A08"); META_G = uuid.UUID("8B7CA206-4790-4B9A-B8FE-575F050F886E")
FILEPARAM = uuid.UUID("CAA16737-FA36-4D43-B3B6-33F0AA44E76B"); VSIZE = uuid.UUID("2FA54224-CD1B-4876-B211-5DBED83BF4B8")
LSS = uuid.UUID("8141BF1D-A96F-4709-BA47-F233A8FAAB5F")
f.seek(192 * 1024); rt = f.read(64 * 1024)
assert rt[:4] == b"regi"
cnt, = struct.unpack_from("<I", rt, 8); regions = {}
for i in range(cnt):
    g = uuid.UUID(bytes_le=rt[16 + 32 * i:32 + 32 * i]); off, ln = struct.unpack_from("<QI", rt, 32 + 32 * i)
    regions[g] = (off, ln)
mo, ml = regions[META_G]; f.seek(mo); md = f.read(ml)
assert md[:8] == b"metadata"
ecount, = struct.unpack_from("<H", md, 10); items = {}
for i in range(ecount):
    e = md[32 + 32 * i:64 + 32 * i]; items[uuid.UUID(bytes_le=e[:16])] = struct.unpack_from("<II", e, 16)
def item(g, fmt): o, l = items[g]; return struct.unpack_from(fmt, md, o)
block, flags = item(FILEPARAM, "<II"); vsize, = item(VSIZE, "<Q"); lss, = item(LSS, "<I")
assert not (flags & 2), "differencing VHDX not supported"
chunk = (2 ** 23 * lss) // block
nblocks = -(-vsize // block)
bo, bl = regions[BAT_G]; f.seek(bo); bat = f.read(bl)
print(f"virtual {vsize} B, block {block >> 20} MiB, logical sector {lss}, {nblocks} blocks, chunk ratio {chunk}")
o = open(dst, "wb"); o.truncate(vsize); present = 0
for b in range(nblocks):
    idx = b + b // chunk                                  # skip interleaved sector-bitmap entries
    ent, = struct.unpack_from("<Q", bat, 8 * idx); state = ent & 7; off = (ent >> 20) << 20
    if state == 6:                                        # PAYLOAD_BLOCK_FULLY_PRESENT
        f.seek(off); data = f.read(min(block, vsize - b * block))
        if data.count(0) != len(data): o.seek(b * block); o.write(data)
        present += 1
    elif state == 7:
        sys.exit("PARTIALLY_PRESENT block (differencing) - unsupported")
o.close(); print(f"{present} blocks copied -> {dst}")
