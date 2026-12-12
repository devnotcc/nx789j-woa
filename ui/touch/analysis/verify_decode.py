#!/usr/bin/env python3
"""Offline verification of Goodix gdix_decrypt (libgdix_tsa.so @ 0x57120) on NX789J GT9916 dumps."""

import os
import struct

PERM = [5, 0, 15, 6, 1, 8, 9, 14, 13, 2, 7, 4, 3, 10, 11, 12]
DUMPS_DIR = os.path.join(os.path.dirname(__file__), "..", "dumps")
DRV, SEN = 18, 40
DISP_W, DISP_H = 1216, 2688


def gdix_decrypt(data: bytes) -> bytes:
    out = bytearray(len(data))
    n_blk = len(data) // 64
    for b in range(n_blk):
        off = b * 64
        words = struct.unpack_from("<16I", data, off)
        dwords = [0] * 16
        for i, w in enumerate(words):
            dwords[PERM[i]] = w ^ 0x5A5A5A5A
        struct.pack_into("<16I", out, off, *dwords)
    rem = n_blk * 64
    out[rem:] = data[rem:]
    return bytes(out)


def load_median_grid(folder: str):
    frames = []
    for k in range(64):
        path = os.path.join(DUMPS_DIR, folder, f"g{k}.bin")
        raw = open(path, "rb").read()
        dec = gdix_decrypt(raw)
        frames.append(struct.unpack("<720h", dec))
    med = []
    spans = []
    for i in range(720):
        vals = sorted(f[i] for f in frames)
        med.append(vals[32])
        spans.append(vals[-1] - vals[0])
    return med, spans


def find_blob(sig_grid, axis_flags=0):
    best_i = max(range(720), key=lambda idx: sig_grid[idx])
    br, bc = best_i // SEN, best_i % SEN
    w_sum = r_sum = c_sum = 0
    for dr in (-1, 0, 1):
        nr = br + dr
        if not (0 <= nr < DRV):
            continue
        for dc in (-1, 0, 1):
            nc = bc + dc
            if not (0 <= nc < SEN):
                continue
            w = max(0, sig_grid[nr * SEN + nc])
            w_sum += w
            r_sum += w * nr
            c_sum += w * nc
    r_f = r_sum / w_sum
    c_f = c_sum / w_sum
    x = int(r_f * (DISP_W - 1) / (DRV - 1))
    y = int(c_f * (DISP_H - 1) / (SEN - 1))
    if axis_flags & 2:
        x = (DISP_W - 1) - x
    if axis_flags & 4:
        y = (DISP_H - 1) - y
    return br, bc, sig_grid[best_i], r_f, c_f, x, y


def main():
    med28, sp28 = load_median_grid("s28_f3")
    medM, _ = load_median_grid("s33_finger_mid")
    medT, _ = load_median_grid("s33_finger_topleft")

    print("=== 1. Untouched s28_f3 after gdix_decrypt ===")
    print(f"Raw range: {min(med28)} .. {max(med28)}")
    print(f"Temporal span (64 frames): max={max(sp28)}, median={sorted(sp28)[360]}, nodes>200={sum(1 for s in sp28 if s > 200)}")

    diff = [medM[i] - medT[i] for i in range(720)]
    print(f"\n=== 2. MID - TOPLEFT decoded diff (range {min(diff)} .. {max(diff)}) ===")
    print("Legend: M = < -400 (MID), m = -400..-150, . = quiet, t = +150..+400, T = > +400 (TOPLEFT)")
    for r in range(DRV):
        row = []
        for c in range(SEN):
            d = diff[r * SEN + c]
            if d < -400:
                row.append("M")
            elif d < -150:
                row.append("m")
            elif d > 400:
                row.append("T")
            elif d > 150:
                row.append("t")
            else:
                row.append(".")
        print(f"{r:02d}: {''.join(row)}")

    sig_mid = [-d for d in diff]
    sig_tl = [d for d in diff]
    print("\n=== 3. Centroids & Screen Mapping (1216x2688, FrameAxisFlags=2: flip X so row17->left) ===")
    for name, sig in [("MID", sig_mid), ("TOPLEFT", sig_tl)]:
        br, bc, pk, rf, cf, x, y = find_blob(sig, axis_flags=2)
        print(f"{name:7s}: peak=({br:2d},{bc:2d}) val={pk:4d} | centroid=({rf:.2f},{cf:.2f}) | screen=({x:4d}, {y:4d})")


if __name__ == "__main__":
    main()
