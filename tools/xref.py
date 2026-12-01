#!/usr/bin/env python3
"""String xrefs for an AArch64 PE disassembled by llvm-objdump (adrp+add pairs, ImageBase 0, raw==VA).
  xref.py <bin> <dis> <regex>   -> for every ascii/utf16 string matching regex: address + referencing instructions
Also writes <dis>.ann with every resolved string inlined as a comment."""
import re, sys
binf, dis, pat = sys.argv[1], sys.argv[2], re.compile(sys.argv[3], re.I)
data = open(binf, "rb").read()

def cstr(a):
    if a >= len(data): return None
    e = data.find(b"\0", a)
    s = data[a:e]
    if len(s) >= 4 and all(32 <= c < 127 or c in (9, 10, 13) for c in s): return s.decode()
    # utf16
    e = a
    while e + 1 < len(data) and data[e:e + 2] != b"\0\0": e += 2
    s = data[a:e]
    try:
        t = s.decode("utf-16le")
        if len(t) >= 4 and all(32 <= ord(c) < 127 for c in t): return "L" + t
    except Exception: pass
    return None

lines = open(dis).read().splitlines()
pages = {}
refs = []
out = []
rx_adrp = re.compile(r"^\s*([0-9a-f]+):\s+adrp\s+(x\d+), 0x([0-9a-f]+)")
rx_add = re.compile(r"^\s*([0-9a-f]+):\s+add\s+(x\d+), (x\d+), #0x([0-9a-f]+)")
for ln in lines:
    m = rx_adrp.match(ln)
    if m: pages[m.group(2)] = int(m.group(3), 16)
    m2 = rx_add.match(ln)
    if m2 and m2.group(3) in pages:
        a = pages[m2.group(3)] + int(m2.group(4), 16)
        s = cstr(a)
        if s:
            refs.append((int(m2.group(1), 16), a, s))
            ln = ln + f"    ; \"{s[:90]}\""
    out.append(ln)
open(dis + ".ann", "w").write("\n".join(out))
for pc, a, s in refs:
    if pat.search(s): print(f"{pc:#08x} -> {a:#07x} {s[:110]!r}")
