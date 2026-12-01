#!/usr/bin/env python3
r"""Wait for the UEFI, open the shell, `type` a file from the ESP over COM3.  python read_log.py \EFI\nx\usbhost.log out.log"""
import re, serial, subprocess, sys, time
path, out = sys.argv[1], sys.argv[2]
end = time.time() + 3600
while "fastboot" not in subprocess.run(["fastboot", "devices"], capture_output=True, text=True).stdout:
    if time.time() > end: sys.exit("UEFI never appeared")
    time.sleep(2)
subprocess.run(["fastboot", "oem", "shell"], capture_output=True)
time.sleep(6)
s = serial.Serial("COM3", 115200, timeout=0.3)
def pump(n):
    b, e = b"", time.time() + n
    while time.time() < e: b += s.read(65536)
    return b
pump(1); s.write(b"\r"); pump(1)
s.write(("type FS0:" + path + "\r").encode())
data = pump(8)
text = re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", data.decode("latin1")).replace("\x00", "")
open(out, "w", newline="\n").write(text)
print(text[-4000:])
