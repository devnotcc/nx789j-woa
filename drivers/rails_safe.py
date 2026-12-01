"""read voltage/enable of known supplies one request at a time; stop at the first request that does not complete"""
import sys
sys.path.insert(0, 'drivers')
import rpmh, cmddb
names = sys.argv[1:] or 'ldof1 ldog3 ldoi3 ldoi1 ldog1 ldod1 ldof2 ldof3 smpf5 smpd4 smpg3 smpi7 ldoj3 ldom1 ldok6'.split()
for n in names:
    a = cmddb.addr(n)
    r = [rpmh.one(a), rpmh.one(a + 4)]
    if any(not x['status'] & 0x10000 for x in r):
        print(n, 'request did not complete, stopping'); break
    print(f"{n}: {r[0]['resp'] & 0x1fff} mV en={r[1]['resp'] & 1}", flush=True)
