import sys,struct,datetime; sys.path.insert(0,'.')
import edlntfs as e
T=int(sys.argv[1]); out=[]
for i,b in e.recs():
    if b[:4]!=b'FILE' or not b[22]&1: continue
    o=struct.unpack_from('<H',b,20)[0]
    if struct.unpack_from('<I',b,o)[0]!=0x10: continue
    m=struct.unpack_from('<Q',b,o+24+8)[0]
    if m>T: out.append((m,i))
out.sort()
for m,i in out:
    p=e.path(i)
    if any(x in p.lower() for x in sys.argv[2:]): print((datetime.datetime(1601,1,1)+datetime.timedelta(microseconds=m//10)).strftime('%m-%d %H:%M:%S'),i,p,e.info(e.rec(i))[2])
