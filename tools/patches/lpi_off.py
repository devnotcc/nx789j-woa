# lpi_off.py in.aml out.aml : switches off the idle states for whole clusters and the whole chip in a built DSDT (flag "enabled" of their _LPI
# entries), and leaves each core's own idle state alone. Windows programs no wake-up timer that survives them, so with the screen off
# the phone went to sleep and never came back.
import sys
d = bytearray(open(sys.argv[1], 'rb').read()); assert d[:4] == b'DSDT' and int.from_bytes(d[4:8], 'little') == len(d) and sum(d) & 255 == 0
for name, pat, n in (('chip (APPS_PC)', '0BA6270B201C01000000', 1), ('cluster (CL5_RET_PLL_OFF)', '0BB8230B251001000001', 2)):
    p = bytes.fromhex(pat); at = [i for i in range(len(d)) if d[i:i + len(p)] == p]
    assert len(at) == n, (name, at)
    for i in at: d[i + 6] = 0
    print(name, 'off at', [hex(i + 6) for i in at])
d[9] = 0; d[9] = -sum(d) & 255
open(sys.argv[2], 'wb').write(d)
