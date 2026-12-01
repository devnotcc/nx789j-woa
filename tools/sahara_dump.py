#!/usr/bin/env python3
"""NX789J crash-dump mode (ZTE 19D2:0112, Sahara memory-debug): print the dump table, read memory, then RESET.
Run in WSL as root after `usbipd attach --wsl --hardware-id 19d2:0112` (see dump_reset.ps1 -Dump).
  sahara_dump.py [--noreset] [--table-out f] [addr:len:outfile ...]     (addr/len hex ok)
Sahara 64-bit: MEMORY_DEBUG_64 (0x10) gives table addr/len; MEMORY_READ_64 (0x11, addr, len) returns raw bytes;
table entries are {u64 save_pref, u64 base, u64 len, char desc[20], char file[20]} = 64 bytes. RESET = 0x07."""
import struct, sys, time
import usb.core, usb.util

args = sys.argv[1:]; noreset = "--noreset" in args; args = [a for a in args if a != "--noreset"]
tout = None
if "--table-out" in args: i = args.index("--table-out"); tout = args[i + 1]; del args[i:i + 2]

def find(timeout=60):
    t = time.time()
    while time.time() - t < timeout:
        d = usb.core.find(idVendor=0x19D2, idProduct=0x0112) or usb.core.find(idVendor=0x05C6, idProduct=0x900E)
        if d: return d
        time.sleep(0.5)
    sys.exit("no dump-mode device in WSL")

d = find()
try: d.get_active_configuration()
except usb.core.USBError: d.set_configuration()
intf = d.get_active_configuration()[(0, 0)]
isbulk = lambda e: usb.util.endpoint_type(e.bmAttributes) == usb.util.ENDPOINT_TYPE_BULK
ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: isbulk(e) and usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: isbulk(e) and usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)

def pkt(t=3000):
    b = bytes(ep_in.read(65536, t)); return struct.unpack_from("<I", b)[0], b
def wr(b): ep_out.write(b, 3000)

cmd, hello = pkt(5000)
assert cmd == 0x01, f"expected HELLO, got {cmd:#x}"
mode = struct.unpack_from("<I", hello, 20)[0]
wr(struct.pack("<IIIIII", 0x02, 48, 2, 1, 0, mode) + b"\0" * 24)
cmd, md = pkt()
assert cmd == 0x10, f"expected MEMORY_DEBUG_64, got {cmd:#x} {md.hex()}"
taddr, tlen = struct.unpack_from("<QQ", md, 8)

CHUNK = int(__import__("os").environ.get("SAHARA_CHUNK", "0x1000"), 0)
def mread(addr, n, chunk=None):
    chunk = chunk or CHUNK
    out = bytearray()
    while len(out) < n:
        c = min(chunk, n - len(out))
        wr(struct.pack("<IIQQ", 0x11, 24, addr + len(out), c))
        got = bytearray()
        while len(got) < c:
            b = bytes(ep_in.read(max(c - len(got), 512), 10000))
            if len(got) == 0 and len(b) == 16 and struct.unpack_from("<I", b)[0] == 0x05:   # ERROR/END packet
                raise IOError(f"read {addr+len(out):#x}+{c:#x} refused: {b.hex()}")
            got += b
        if c % 512 == 0:                       # device terminates 512-multiple transfers with a ZLP: drain it
            try: ep_in.read(512, 200)
            except usb.core.USBTimeoutError: pass
        out += got
    return bytes(out)

tab = mread(taddr, tlen, 0x1000)
if __import__("os").environ.get("SAHARA_PROBE"):
    for sz in (0x200, 0x400, 0x1000, 0x10000, 0x40000, 0x100000):
        try: mread(0x800001e8, sz, sz); print(f"probe {sz:#x} ok")
        except Exception as e: print(f"probe {sz:#x} FAIL {e}"); break
lines = []
for i in range(0, len(tab) - 63, 64):
    pref, base, ln = struct.unpack_from("<QQQ", tab, i)
    desc = tab[i + 24:i + 44].split(b"\0")[0].decode("latin1"); fn = tab[i + 44:i + 64].split(b"\0")[0].decode("latin1")
    if ln: lines.append(f"{base:#014x} {ln:#012x} pref {pref:#x} {desc:20s} {fn}")
print(f"table @ {taddr:#x} len {tlen:#x}: {len(lines)} regions"); print("\n".join(lines))
if tout: open(tout, "w").write("\n".join(lines) + "\n")

for spec in args:
    a, n, f = spec.split(":", 2); a, n = int(a, 0), int(n, 0)
    t = time.time()
    try:
        data = mread(a, n); open(f, "wb").write(data); print(f"read {a:#x}+{n:#x} -> {f} ({n / max(time.time() - t, 1e-3) / 1e6:.1f} MB/s)")
    except Exception as e:
        print(f"read {a:#x}+{n:#x} FAILED: {e}")

if not noreset:
    wr(struct.pack("<II", 0x07, 8))
    try: c, _ = pkt(); print("RESET_RESP" if c == 0x08 else f"reset -> {c:#x}")
    except Exception as e: print("reset sent", e)
