#!/usr/bin/env python3
"""Drive the NX789J UEFI shell over the SunUEFI USB serial.
  python uefi_shell.py COM3 "cmd1" "cmd2" ...      run shell commands, print output
  python uefi_shell.py COM3 --run \\EFI\\nx\\FbTest.efi   find the FS that has the file and start it
Start the shell first with `fastboot oem shell` while the boot menu is up."""
import re, serial, sys, time
port, args = sys.argv[1], sys.argv[2:]
s = serial.Serial(port, 115200, timeout=0.2)

def cmd(c, idle=2.0, maxt=120):
    s.reset_input_buffer(); s.write(c.encode() + b"\r"); buf = b""; last = t0 = time.time()
    while time.time() - last < idle and time.time() - t0 < maxt:
        d = s.read(65536)
        if d:
            buf += d; last = time.time()
            if re.search(rb"FS\d+:\\[^>]*> ?$|Shell> ?$", buf.rstrip() + b" "): break
    return re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", buf.decode("latin1"))

if args and args[0] == "--run":
    path = args[1]
    maps = cmd("map -r", idle=3)
    fss = sorted(set(re.findall(r"\b(FS\d+):", maps, re.I)), key=lambda x: int(x[2:]))
    print("filesystems:", fss)
    for fs in fss:
        out = cmd(f"ls {fs}:{path}")
        if "File Not Found" not in out and "Invalid" not in out and path.split("\\")[-1].lower() in out.lower():
            print("found on", fs, "- starting")
            s.write(f"{fs}:{path}\r".encode()); time.sleep(2)
            print(re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", s.read(65536).decode("latin1"))[-300:])
            sys.exit(0)
    sys.exit("not found on any FS")
for c in args:
    print(f"### {c}\n{cmd(c)}")
