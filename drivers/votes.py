"""Read-only: current RPMh votes of the rails and bus nodes the GPU needs. One request at a time, stops at the first oddity.
usage (from woa-redmagic): python drivers/votes.py [ssh-alias]"""
import sys
sys.path.insert(0, 'drivers')
import peek
peek.SSH = ['ssh', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=15', sys.argv[1] if len(sys.argv) > 1 else 'nx']
import rpmh
rpmh.run = peek.run
busy = peek.run([(0, rpmh.CONTROL, 0), (0, rpmh.CMD_ENABLE, 0), (0, rpmh.STATUS, 0)])
print('slot: control %08x enable %08x status %08x' % tuple(busy))
if busy[0] & 0x01000000 or busy[1]: raise SystemExit('slot in use, not touching it')
for n, a in (('cx.lvl', 0x30000), ('mx.lvl', 0x30010), ('mxc.lvl', 0x300A0), ('SH0', 0x50004), ('MC0', 0x50000), ('ACV', 0x50068)):
    r = rpmh.one(a)
    ok = r['status'] & 0x10000 and not r['busy_before']
    print(f"{n}: {r['resp']:#010x} status {r['status']:#x}" + ('' if ok else '  NOT COMPLETE, stopping'), flush=True)
    if not ok: break
