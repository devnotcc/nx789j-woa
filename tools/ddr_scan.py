#!/usr/bin/env python3
"""Scan a raw DDR dump for UEFI/KEP log lines, PE images (by RSDS pdb name) and Windows markers.
  python ddr_scan.py dump.bin base_hex"""
import mmap, re, sys
f = open(sys.argv[1], 'rb'); m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ); B = int(sys.argv[2], 16)
BS = chr(92).encode()
for pat in [rb'\[KEP\][ -~]{0,120}', rb'ExitBootServices[ -~]{0,80}', rb'BugCheck[ -~]{0,60}']:
    hits = [(B + x.start(), x.group()) for x in re.finditer(pat, m)]
    print(pat, len(hits))
    for a, g in hits[:12]: print('  ', hex(a), g[:140])
pdbs = {}
for x in re.finditer(rb'RSDS.{20}([ -~]{4,160}?\.pdb)\x00', m, re.S):
    n = x.group(1).split(BS)[-1]; pdbs.setdefault(n, []).append(B + x.start())
print('PDBs:')
for n, a in sorted(pdbs.items()): print(' ', n.decode(), len(a), [hex(v) for v in a[:4]])
