#!/usr/bin/env python3
"""Write pixels directly into the GOP framebuffer from the UEFI shell, bypassing GOP Blt, to test whether
direct framebuffer writes (what winload/Windows do) reach the command-mode panel.
  python fbpoke.py COM3 [rows=16] [offset_rows=1300]
Uses `mm <addr> -w 8` interactive mode: each typed value is written and the address advances by 8.
Paints `rows` full-width white rows (1216 px BGRA = 608 qwords/row) starting at row `offset_rows`."""
import serial, sys, time, re
port = sys.argv[1]; rows = int(sys.argv[2]) if len(sys.argv) > 2 else 16
off = int(sys.argv[3]) if len(sys.argv) > 3 else 1300
FB, PITCH = 0xFC800000, 1216 * 4
s = serial.Serial(port, 115200, timeout=0.2)
def drain(t=1.0):
    buf = b""; last = time.time()
    while time.time() - last < t:
        d = s.read(65536)
        if d: buf += d; last = time.time()
    return re.sub(rb"\x1b\[[0-9;?]*[A-Za-z]", b"", buf).decode("latin1")
s.write(b"\r"); print(drain()[-120:])
s.write(f"mm {FB + off * PITCH:X} -w 8\r".encode()); print(drain()[-200:])
n = rows * 608; t = time.time()
for i in range(n):
    s.write(b"FFFFFFFFFFFFFFFF\r")
    if i % 256 == 255: drain(0.05)
s.write(b"q\r"); tail = drain(3)
print(tail[-300:]); print(f"{n} qwords written in {time.time() - t:.0f}s")
