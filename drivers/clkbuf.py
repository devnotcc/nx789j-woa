import sys
sys.path.insert(0, 'drivers')
import rpmh, cmddb
for n in ['clka1', 'clka2', 'clka3', 'clka4', 'clka6', 'clka8']:
    a = cmddb.addr(n)
    print(n, hex(a), 'enable', hex(rpmh.one(a + 4)['resp']), 'v', hex(rpmh.one(a)['resp']))
