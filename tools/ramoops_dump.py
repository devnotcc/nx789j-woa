#!/usr/bin/env python3
"""Dump Android's console-ramoops (0xE4A00000, 2 MiB, persistent_ram 'DBGC' buffer) from the UEFI shell over the
SunUEFI USB serial (COM3).  The UEFI never maps 0xE4A00000-0xE4C00000, so the last kernel log survives a reboot.
  python ramoops_dump.py COM3 out.txt [tail_bytes]
Prereq: phone in our UEFI, shell started (fastboot oem shell). Uses shell `dmem <addr> <len>`."""
import re, serial, struct, sys, time
port, out = sys.argv[1], sys.argv[2]; TAIL = int(sys.argv[3]) if len(sys.argv) > 3 else 0x10000
BASE, SIZE = 0xE4A00000, 0x200000
s = serial.Serial(port, 115200, timeout=0.2)

def cmd(c, idle=1.5, maxt=600):
    s.reset_input_buffer(); s.write(c.encode() + b"\r"); buf = b""; last = time.time(); t0 = last
    while time.time() - last < idle and time.time() - t0 < maxt:
        d = s.read(65536)
        if d:
            buf += d; last = time.time()
            if buf.rstrip().endswith(b">") and b"Shell>" in buf[-64:]: break
    return re.sub(rb"\x1b\[[0-9;?]*[A-Za-z]", b"", buf).decode("latin1")

def dmem(addr, n):
    txt = cmd(f"dmem {addr:x} {n:x}", idle=2.5)
    data = bytearray()
    for m in re.finditer(r"^\s*([0-9A-Fa-f]{8,16}):((?:[\s-]+[0-9A-Fa-f]{2}){1,16})", txt, re.M):
        data += bytes(int(x, 16) for x in m.group(2).replace("-", " ").split())   # dmem prints 'xx xx-xx xx'
    assert len(data) == n, f"dmem parse: got {len(data)} of {n} bytes"
    return bytes(data), txt

cmd("", idle=1)                                    # wake the shell
hdr, raw = dmem(BASE, 0x20)
if len(hdr) < 12:
    sys.exit("could not parse dmem output:\n" + raw[-800:])
sig, start, size = struct.unpack_from("<4sII", hdr)
print(f"sig={sig!r} start={start:#x} size={size:#x}")
if sig != b"DBGC":
    print("no persistent_ram signature - ramoops empty/overwritten; header:", hdr.hex());
cap = SIZE - 12; size = min(size, cap); start = min(start, cap)
# ring buffer: oldest data at start..size (if wrapped), newest ends at start; we want the newest TAIL bytes
want = min(TAIL, size)
end = start if size == cap else size              # wrapped -> newest ends at 'start'
chunks = []
lo = end - want
if lo >= 0: chunks.append((lo, want))
else: chunks += [(cap + lo, -lo), (0, end)]
log = b""
for off, n in chunks:
    for a in range(off, off + n, 0x4000):
        d, _ = dmem(BASE + 12 + a, min(0x4000, off + n - a)); log += d
open(out, "wb").write(log)
print(f"{len(log)} bytes -> {out}")
