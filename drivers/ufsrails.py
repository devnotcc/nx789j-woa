"""Read-only: what the supplies of the storage get now (votes in the power firmware), next to the device tree's values.  python drivers/ufsrails.py nxts"""
import sys
sys.path.insert(0,'drivers')
import peek
peek.SSH=['ssh','-o','BatchMode=yes','-o','ConnectTimeout=15',sys.argv[1]]
import rpmh; rpmh.run=peek.run
import cmddb
print('ldo modes: 2 retention? 4 low power, 7 full (raw below)')
for n,what,mv in (('ldoj1','link, analog 0.9 V',912),('ldog3','link, clock 1.2 V',1200),('ldoi3','reference 0.88 V',880),('ldof1','reference generator',880),('ldob17','chip 2.5 V',2504),('ldod1','chip 1.2 V',1200),('ldoi2','reference clock pad',1200),('smpi7','feeds ldod1',1256)):
    a=cmddb.addr(n); r=[rpmh.one(a+o) for o in (0,4,8)]
    print(f"{n:7s} {what:22s} Android {mv} mV | now {r[0]['resp']&0xffff} mV on {r[1]['resp']&1} mode {r[2]['resp']&15}", '' if all(x['status']&0x10000 and not x['busy_before'] for x in r) else 'INCOMPLETE', flush=True)
