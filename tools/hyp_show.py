"""Last lines of the hypervisor's log from a .hyp file of dump_reset_serial.py. usage: hyp_show.py file [lines]"""
import sys, re
b = open(sys.argv[1], 'rb').read(); n = int(sys.argv[2]) if len(sys.argv) > 2 else 8
L = [x.decode() for x in re.findall(rb'\d+ +\d+\.\d{6} [\x20-\x7e]+', b[0x280000:0x2c0000])]
print('\n'.join(x[:230] for x in sorted(L, key=lambda x: float(x.split()[1]))[-n:]))
