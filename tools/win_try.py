#!/usr/bin/env python3
"""From the UEFI shell over USB serial: arm the watchdog, launch Windows bootmgfw, log serial until it drops.
  python win_try.py COM3 out.log [bite_s=90] [efi=\\EFI\\Microsoft\\Boot\\bootmgfw.efi]
Prereq: `fastboot oem shell` done. After the serial port vanishes, run dump_reset.ps1."""
import re, serial, sys, time
port, out = sys.argv[1], sys.argv[2]
bite = sys.argv[3] if len(sys.argv) > 3 else "90"
B = chr(92)
efi = sys.argv[4] if len(sys.argv) > 4 else B.join(["", "EFI", "Microsoft", "Boot", "bootmgfw.efi"])
s = serial.Serial(port, 115200, timeout=0.3)
log = open(out, "wb"); t0 = time.time()
def pump(sec):
    end = time.time() + sec
    while time.time() < end:
        d = s.read(65536)
        if d: log.write(d); log.flush(); sys.stdout.write(re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", d.decode("latin1")))
s.write(b"\r"); pump(1)
s.write(f"FS0:{B}EFI{B}nx{B}WdtArm.efi {bite}\r".encode()); pump(2)
s.write(f"FS0:{efi}\r".encode())
try:
    pump(600)
except Exception as e:
    print(f"\n[serial gone after {time.time() - t0:.1f}s: {type(e).__name__}]")
