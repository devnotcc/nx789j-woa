import re, sys
strs = {}
for l in open('re/pcie/str.txt', errors='replace'):
    m = re.match(r'\s*\[\s*([0-9a-f]+)\]\s(.*)', l)
    if m: strs[int(m.group(1), 16)] = m.group(2).rstrip()
def at(off):
    if off in strs: return strs[off]
    k = max((o for o in strs if o <= off), default=None)
    return strs[k][off - k:] if k is not None else '?'
lines = open('re/pcie/pci.dis').read().split('\n')
want = sys.argv[1]
on = False
for i, l in enumerate(lines):
    m = re.match(r'[0-9a-f]+ <(\w+)>:', l)
    if m: on = m.group(1) == want; continue
    if not on: continue
    s = l.strip()
    if 'R_AARCH64_ADD_ABS_LO12_NC' in s or 'ADR_PREL' in s:
        r = re.search(r'\.rodata\.str1\.1(?:\+0x([0-9a-f]+))?', s)
        if r and 'ADD_ABS' in s:
            t = at(int(r.group(1) or '0', 16))
            if 'PCIe' in t or len(t) > 6: print('      "' + t[:90] + '"')
        continue
    if 'R_AARCH64_CALL26' in s: print('   CALL', s.split()[-1]); continue
    if re.search(r'\b(bl|b\.\w+)\b', s) and 'bl\t' in s:
        t = re.search(r'<(\w+)', s)
        if t and t.group(1) != want: print('   call', t.group(1))
        continue
    if re.search(r':\s+(mov\s+w\d, #|add\s+x\d+, x\d+, #|ldr\s+[wx]\d+, \[x\d+, #|orr\s|and\s)', s): print('     ', s.split(':', 1)[1].strip())
