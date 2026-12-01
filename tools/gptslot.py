#!/usr/bin/env python3
"""Inspect / fix Qualcomm A/B slot flags in a 4K-sector GPT (primary or backup blob).

  gptslot.py show <gpt.bin> [primary|backup]
  gptslot.py fix  <in.bin> <out.bin> [primary|backup] <suffix>   # clears ONLY the unbootable bit (55) on *<suffix>
  gptslot.py lun  <lun.img>                                      # show primary + backup of a full LUN image

Attribute bits (Qualcomm): 48-49 priority, 50 active, 51-53 retry count, 54 successful, 55 unbootable.
A blob is: primary = sector0 (PMBR) + sector1 header + entries;  backup = entries + header in the LAST sector.
"""
import struct, sys, zlib
SS = 4096

def parse(blob, kind):
    hdr_off = SS if kind == "primary" else len(blob) - SS
    h = blob[hdr_off:hdr_off + 92]
    assert h[:8] == b"EFI PART", f"no GPT header at {hdr_off:#x}"
    hsize, = struct.unpack_from("<I", h, 12)
    n, esz, ecrc = struct.unpack_from("<III", h, 80)
    ent_off = SS * 2 if kind == "primary" else 0
    return hdr_off, hsize, n, esz, ent_off, ecrc

def entries(blob, kind):
    hdr_off, hsize, n, esz, ent_off, _ = parse(blob, kind)
    for i in range(n):
        o = ent_off + i * esz
        e = blob[o:o + esz]
        if e[:16] == bytes(16): continue
        name = e[56:128].decode("utf-16le").rstrip("\0")
        attr, = struct.unpack_from("<Q", e, 48)
        yield i, o, name, attr

def flags(a):
    b = a >> 48
    return f"prio={b&3} active={b>>2&1} retry={b>>3&7} succ={b>>6&1} UNBOOT={b>>7&1} (byte6=0x{b&0xff:02x})"

def show(blob, kind):
    _, _, n, esz, ent_off, ecrc = parse(blob, kind)
    ok = zlib.crc32(blob[ent_off:ent_off + n * esz]) & 0xffffffff == ecrc
    print(f"--- {kind}: entries CRC {'OK' if ok else 'BAD'}")
    for i, o, name, a in entries(blob, kind):
        if name.endswith("_a") or name.endswith("_b"):
            if (a >> 48) & 0xff or name.startswith(("boot", "recovery", "vendor_boot", "init_boot", "dtbo", "vbmeta")):
                print(f"  {name:22} {flags(a)}")

def fix(blob, kind, suffix):
    blob = bytearray(blob)
    hdr_off, hsize, n, esz, ent_off, _ = parse(blob, kind)
    changed = []
    for i, o, name, a in entries(blob, kind):
        if name.endswith(suffix) and a >> 55 & 1:
            struct.pack_into("<Q", blob, o + 48, a & ~(1 << 55)); changed.append(name)
    ecrc = zlib.crc32(blob[ent_off:ent_off + n * esz]) & 0xffffffff
    struct.pack_into("<I", blob, hdr_off + 88, ecrc)
    struct.pack_into("<I", blob, hdr_off + 16, 0)
    struct.pack_into("<I", blob, hdr_off + 16, zlib.crc32(blob[hdr_off:hdr_off + hsize]) & 0xffffffff)
    return bytes(blob), changed

if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "lun":
        with open(sys.argv[2], "rb") as f:
            prim = f.read(6 * SS); f.seek(-5 * SS, 2); back = f.read(5 * SS)
        show(prim, "primary"); show(back, "backup")
    elif cmd == "show":
        show(open(sys.argv[2], "rb").read(), sys.argv[3] if len(sys.argv) > 3 else "primary")
    elif cmd == "fix":
        out, ch = fix(open(sys.argv[2], "rb").read(), sys.argv[4], sys.argv[5])
        open(sys.argv[3], "wb").write(out); print("cleared unbootable on:", ch); show(out, sys.argv[4])
