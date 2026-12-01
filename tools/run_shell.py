r"""fastboot oem shell, run one command, stream serial to a file until it drops or secs elapse.
  python run_shell.py out.log "FS0:\EFI\nx\UsbHost.efi info" [secs]"""
import re, serial, subprocess, sys, time
out, cmd = sys.argv[1], sys.argv[2]; secs = int(sys.argv[3]) if len(sys.argv) > 3 else 15
end = time.time() + 120
while "fastboot" not in subprocess.run(["fastboot", "devices"], capture_output=True, text=True).stdout:
    if time.time() > end: sys.exit("UEFI not present")
    time.sleep(2)
subprocess.run(["fastboot", "oem", "shell"], capture_output=True); time.sleep(6)
s = serial.Serial("COM3", 115200, timeout=0.3); log = open(out, "w", newline="\n")
def pump(n):
    e = time.time() + n
    while time.time() < e:
        d = s.read(65536)
        if d:
            t = re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", d.decode("latin1")).replace("\x00", "")
            log.write(t); log.flush(); sys.stdout.write(t); sys.stdout.flush()
try:
    pump(1); s.write(b"\r"); pump(1); s.write((cmd + "\r").encode()); pump(secs)
except Exception as e:
    print(f"\n[serial gone: {type(e).__name__}]")
