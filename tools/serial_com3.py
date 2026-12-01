"""Send commands to the already-open UEFI shell on COM3.  python serial_com3.py out.log "cmd1" "cmd2" ..."""
import re, serial, sys, time
s = serial.Serial("COM3", 115200, timeout=0.3); log = open(sys.argv[1], "a", newline="\n")
def pump(n):
    e = time.time() + n
    while time.time() < e:
        d = s.read(65536)
        if d:
            t = re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", d.decode("latin1")).replace("\x00", "")
            log.write(t); log.flush(); sys.stdout.write(t); sys.stdout.flush()
try:
    pump(1)
    for c in sys.argv[2:]:
        s.write((c + "\r").encode()); pump(4)
except Exception as e:
    print(f"\n[serial gone: {type(e).__name__}]")
