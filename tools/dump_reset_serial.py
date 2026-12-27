"""Take the NX789J out of ZTE memory-dump mode from Windows, over its serial port (19D2:0112, no usbipd/WSL needed).
Sahara: optional HELLO -> HELLO_RESP, then RESET (0x07). Exit 0 = the port went away. Before the reset it saves the drivers' black box (64 KB at
0xFF2F0000, see drivers/nxgpu/bb.h) to live/bb/; that never stands in the way of the reset. Writes no phone memory."""
import struct, sys, time, os
import serial
from serial.tools import list_ports
ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == (0x19D2, 0x0112)]
if len(ports) != 1: sys.exit(f"dump-mode ports found: {ports}")
def there(): return any(p.device == ports[0] for p in list_ports.comports())
s = serial.Serial(ports[0], 115200, timeout=2, write_timeout=3)
def pkt():
    b = s.read(8)
    if len(b) < 8: return None, b
    c, n = struct.unpack("<II", b)
    return c, b + (s.read(n - 8) if 8 < n <= 4096 else b"")
def mread(at, size, end, step=0x1000):
    out = bytearray()
    while len(out) < size:
        n = min(step, size - len(out))
        s.write(struct.pack("<IIQQ", 0x11, 24, at + len(out), n))
        got = b""
        while len(got) < n:
            d = s.read(n - len(got))
            if not d or time.time() > end: raise IOError(f"only {len(got)} bytes at {at + len(out):#x}: {got[:16].hex()}")
            got += d
            if len(got) == 16 and got[0] == 5: raise IOError("refused " + got.hex())
        out += got
    return bytes(out)
def blackbox():
    end = time.time() + 20
    out = mread(0xFF2F0000, 0x10000, end)
    d = r"C:\zte\woa-redmagic\live\bb"; os.makedirs(d, exist_ok=True)
    f = os.path.join(d, time.strftime("%m%d-%H%M%S.bin")); open(f, "wb").write(out)
    why = []                                # why the chip restarted, as its own dump table names it
    for name, at, n in (("rst_stat", 0xB811F038, 4), ("pon", 0xB811F048, 8), ("fsm_sts", 0xB811F008, 4), ("fsm_ctrl", 0xB811F018, 4), ("dbg_en", 0xB811F028, 4), ("pon_hist", 0xB811F058, 0x108), ("pon_hist2", 0xB811F168, 8)):
        try: why.append(f"{name} {mread(at, n, end).hex()}")
        except Exception as e: why.append(f"{name}: {e}"); break
    try:
        im = mread(0x14680000, 0x2A000, time.time() + 15)       # chip memory with boot and crash notes; ends before 0x146AA000 on purpose
        open(f + ".imem", "wb").write(im)
        k = im.find(b"SGIFtlErr")
        if k > 0 and any(im[k + 16:k + 48]):                    # the hypervisor gave up: its memory, for its log
            t = time.time(); h = open(f + ".hyp", "wb")
            for i in range(0x18):
                if time.time() - t > 40: break
                h.write(mread(0x80000000 + i * 0x100000, 0x100000, time.time() + 12, 0x10000))
            why.append(f"hyp: {h.tell()} bytes in {time.time() - t:.0f} s"); h.close()
    except Exception as e: why.append(f"imem: {e}")
    open(f + ".why.txt", "w").write("\n".join(why) + "\n")
    print("black box saved:", f, struct.unpack_from("<I", out, 0)[0] == 0x3142584E, struct.unpack_from("<I", out, 0x4000)[0] == 0x3242584E)
try:
    c, b = pkt(); print("first packet:", c, b.hex()[:64])
    if c in (1, None):                      # its HELLO often comes before the port is open: answer it all the same (2 = memory debug)
        s.write(struct.pack("<IIIIII", 2, 48, 2, 1, 0, struct.unpack_from("<I", b, 20)[0] if c == 1 else 2) + b"\0" * 24)
        c, b = pkt(); print("after hello:", c)
        try: blackbox()
        except Exception as e: print("black box not read:", e)
    s.write(struct.pack("<II", 7, 8))
    c, b = pkt(); print("reset answer:", c, b.hex()[:32], "(8 = accepted)")
except (serial.SerialException, OSError) as e: print("port closed:", e)
finally:
    try: s.close()
    except Exception: pass
for _ in range(20):
    if not there(): print("phone left dump mode"); sys.exit(0)
    time.sleep(0.5)
sys.exit("still in dump mode")
