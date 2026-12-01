import sys, re, struct, subprocess, uuid
path = sys.argv[1]
d = open(path, "rb").read()
pe = struct.unpack_from("<I", d, 0x3c)[0]; nsec = struct.unpack_from("<H", d, pe+6)[0]; opt = struct.unpack_from("<H", d, pe+20)[0]
base = struct.unpack_from("<Q", d, pe+24+24)[0]
secs = []
for i in range(nsec):
    o = pe+24+opt+40*i; vs, va, rs, ro = struct.unpack_from("<IIII", d, o+8); secs.append((va, max(vs,rs), ro, d[o:o+8].rstrip(b"\0")))
def off(va):
    for v, s, r, n in secs:
        if v <= va < v+s: return r + va - v
def cstr(va):
    o = off(va)
    if o is None: return None
    m = re.match(rb"[ -~\r\n]{3,}", d[o:o+120]); return m.group().decode().strip() if m else None
dis = subprocess.run(["llvm-objdump-19", "-d", "--no-show-raw-insn", path], capture_output=True, text=True).stdout
regs = {}
for line in dis.splitlines():
    m = re.match(r"\s*([0-9a-f]+):\s+(\S+)\s*(.*)", line)
    if not m: continue
    addr = int(m.group(1), 16) - base if int(m.group(1),16) >= base and base else int(m.group(1),16)
    op, args = m.group(2), m.group(3)
    note = ""
    a = [x.strip() for x in args.split(",")]
    if op == "adrp":
        t = int(a[1].split()[0], 0); t = t - base if base and t >= base else t; regs[a[0]] = t
    elif op == "adr":
        t = int(a[1].split()[0], 0); t = t - base if base and t >= base else t
        s = cstr(t); note = f"  ; ={t:#x} {s!r}" if s else f"  ; ={t:#x}"
    elif op == "add" and len(a) == 3 and a[1] in regs and a[2].startswith("#"):
        t = regs[a[1]] + int(a[2][1:], 0); s = cstr(t)
        o = off(t); g = str(uuid.UUID(bytes_le=d[o:o+16])) if o is not None else ""
        note = f"  ; ={t:#x} {s!r}" if s else f"  ; ={t:#x} guid?{g}"
    print(f"{addr:#07x}: {op} {args}{note}")
