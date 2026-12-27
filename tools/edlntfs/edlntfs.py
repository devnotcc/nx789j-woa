"""Read files from the phone's Windows partition over EDL. READ ONLY.  edlntfs.py enter | mft | find <name>... | get <record>... | reset
Never writes to the phone. State (partition start, runs, MFT copy) lives in D:/nx789j-flash-20261226/edlntfs."""
import os, re, struct, subprocess, sys, time, json
T='C:/zte/bin/tool/Win/'; PROG=r'C:\zte\bin\res\NX789J\devprg'; X='C:/zte/backup/tools/reflash-20261226/'
W='D:/nx789j-flash-20261226/edlntfs/'; WIN=35176192; WINLEN=26214651; S=4096
os.makedirs(W,exist_ok=True)
def port():
    o=subprocess.run(['powershell','-NoProfile','-Command',"Get-PnpDevice -PresentOnly -Class Ports -EA SilentlyContinue | ? InstanceId -like '*VID_05C6&PID_9008*' | % FriendlyName"],capture_output=True,text=True).stdout
    m=re.findall(r'\((COM\d+)\)',o); return m[0] if len(m)==1 else None
def enter():
    p=port()
    if not p:
        assert subprocess.run(['adb','shell','getprop','ro.product.model'],capture_output=True,text=True,timeout=10).stdout.strip()=='NX789J'
        subprocess.run(['adb','reboot','edl'],timeout=15)
        for _ in range(20):
            time.sleep(1); p=port()
            if p: break
    assert p,'no EDL port'
    time.sleep(2)
    r=subprocess.run([T+'QSaharaServer.exe','-p','\\\\.\\'+p,'-s','13:'+PROG],capture_output=True,text=True,cwd=W,timeout=60); assert r.returncode==0,r.stdout[-500:]
    time.sleep(2)
    r=subprocess.run([T+'qcedlcmdhelper.exe','-p',p,'-m','xml','-f',X+'configure_zte.xml'],capture_output=True,text=True,cwd=W,timeout=60); assert r.returncode==0,r.stdout[-500:]
    print('in EDL on',p)
def read(runs,name):
    """runs: [(lcn,len)] relative to win; result one file"""
    p=port(); assert p
    parts=[]; xml='<?xml version="1.0" ?>\n<data>\n'
    for i,(l,n) in enumerate(runs):
        assert 0<=l and n>0 and l+n<=WINLEN+1,(l,n)
        f=f'part{i}.bin'; parts.append(f)
        if os.path.exists(W+f): os.remove(W+f)
        xml+=f'  <read filename="{f}" label="win" physical_partition_number="0" start_sector="{WIN+l}" num_partition_sectors="{n}" SECTOR_SIZE_IN_BYTES="4096"/>\n'
    open(W+'read.xml','w').write(xml+'</data>\n')
    r=subprocess.run([T+'fh_loader.exe','--port=\\\\.\\'+p,'--memoryname=ufs','--sendxml='+W+'read.xml','--skip_config','--noprompt','--mainoutputdir='+W],capture_output=True,text=True,cwd=W,timeout=580)
    assert r.returncode==0 and 'All Finished Successfully' in r.stdout,r.stdout[-800:]
    with open(W+name,'wb') as o:
        for f,(l,n) in zip(parts,runs):
            d=open(W+f,'rb').read(); assert len(d)==n*S,(f,len(d),n*S); o.write(d); os.remove(W+f)
def fix(b):
    b=bytearray(b)
    if b[:4] not in (b'FILE',b'INDX',b'RSTR'): return None
    uo,uc=struct.unpack_from('<HH',b,4)
    for i in range(1,uc):
        e=i*512-2
        if b[e:e+2]!=b[uo:uo+2]: return None
        b[e:e+2]=b[uo+2*i:uo+2*i+2]
    return b
def attrs(r):
    o=struct.unpack_from('<H',r,20)[0]
    while o+16<=len(r):
        t,l=struct.unpack_from('<II',r,o)
        if t==0xFFFFFFFF or l<16: return
        nl,no=r[o+9],struct.unpack_from('<H',r,o+10)[0]
        yield t,r[o+no:o+no+2*nl].decode('utf-16le','replace'),r[o+8],o,l
        o+=l
def runs(r,o):
    p=o+struct.unpack_from('<H',r,o+32)[0]; out=[]; l=0
    while r[p]:
        a,b=r[p]&15,r[p]>>4; n=int.from_bytes(r[p+1:p+1+a],'little')
        if b: l+=int.from_bytes(r[p+1+a:p+1+a+b],'little',signed=True); out.append((l,n))
        else: out.append((None,n))
        p+=1+a+b
    return out
def mft():
    t=time.time(); read([(0,1)],'boot.bin'); b=open(W+'boot.bin','rb').read()
    assert b[3:7]==b'NTFS'; bps,spc=struct.unpack_from('<HB',b,11); lcn=struct.unpack_from('<Q',b,48)[0]; c=struct.unpack_from('<b',b,64)[0]
    rs=1<<-c if c<0 else c*bps*spc; assert bps*spc==S,(bps,spc)
    read([(lcn,1)],'mft0.bin'); r=fix(open(W+'mft0.bin','rb').read()[:rs])
    R=[runs(r,o) for t_,n,nr,o,l in attrs(r) if t_==0x80][0]; al=[1 for a in attrs(r) if a[0]==0x20]
    print('record size',rs,'runs',R,'clusters',sum(n for _,n in R),'attribute list' if al else '',flush=True)
    json.dump({'rs':rs,'runs':R},open(W+'state.json','w'))
    if sum(n for _,n in R)*S<3<<30: read(R,'mft.bin'); print('MFT saved, %.0f s'%(time.time()-t))
def recs():
    st=json.load(open(W+'state.json')); rs=st['rs']; f=open(W+'mft.bin','rb'); i=0
    while True:
        b=f.read(rs*4096)
        if not b: return
        for k in range(len(b)//rs):
            yield i,b[k*rs:k*rs+rs]; i+=1
def info(r):
    nm=None; par=None; d=[]
    for t,n,nr,o,l in attrs(r):
        if t==0x30:
            q=o+struct.unpack_from('<H',r,o+20)[0]; s=r[q+66:q+66+2*r[q+64]].decode('utf-16le','replace')
            if r[q+65]!=2 or nm is None: nm=s; par=struct.unpack_from('<Q',r,q)[0]&0xFFFFFFFFFFFF
        if t==0x80 and not n: d.append((nr,struct.unpack_from('<Q',r,o+48)[0] if nr else struct.unpack_from('<I',r,o+16)[0]))
    return nm,par,d
def rec(i):
    st=json.load(open(W+'state.json')); rs=st['rs']; f=open(W+'mft.bin','rb'); f.seek(i*rs); return fix(f.read(rs))
def path(i):
    p=[]
    for _ in range(30):
        if i==5: break
        r=rec(i); n=info(r) if r else (None,None,[])
        p.append(n[0] or '?'); i=n[1]
        if i is None: break
    return '\\'.join(reversed(p))
def find(names):
    names=[n.lower() for n in names]; pat=[n.encode('utf-16le') for n in names]
    for i,b in recs():
        if b[:4]!=b'FILE' or not b[22]&1: continue
        low=b.lower()
        if not any(p in low for p in pat): continue
        r=fix(b)
        if r is None: print(i,'torn record'); continue
        nm,par,d=info(r)
        if nm and any(n in nm.lower() for n in names): print(i,path(i),'resident/size',d,'base',struct.unpack_from('<Q',r,32)[0]&0xFFFFFFFFFFFF)
def get(i):
    ext=[]
    r=rec(i); nm=info(r)[0]
    for t,n,nr,o,l in attrs(r):
        if t==0x80 and not n:
            if not nr:
                z,q=struct.unpack_from('<IH',r,o+16); d=bytes(r[o+q:o+q+z])
            else:
                z,init=struct.unpack_from('<QQ',r,o+48); R=runs(r,o); assert all(a is not None for a,_ in R)
                read(R,'get.tmp'); d=open(W+'get.tmp','rb').read()[:z]; print('   written part',init,'runs',R)
            open(W+f'{i}_{nm}','wb').write(d); print('saved',W+f'{i}_{nm}',len(d)); return
    for j,b in recs():                                          # data kept in extension records
        if b[:4]==b'FILE' and struct.unpack_from('<Q',b,32)[0]&0xFFFFFFFFFFFF==i:
            r=fix(b)
            for t,n,nr,o,l in attrs(r):
                if t==0x80 and not n and nr:
                    v=struct.unpack_from('<Q',r,o+16)[0]; ext.append((v,runs(r,o),struct.unpack_from('<Q',r,o+48)[0] if v==0 else None))
    if not ext: print('no plain data in record',i); return
    ext.sort(key=lambda e:e[0]); z=ext[0][2]; R=[q for e in ext for q in e[1]]
    for k in range(0,len(R),200): read(R[k:k+200],f'get{k}.tmp')
    d=b''.join(open(W+f'get{k}.tmp','rb').read() for k in range(0,len(R),200))[:z]
    open(W+f'{i}_{nm}','wb').write(d); print('saved',W+f'{i}_{nm}',len(d),'pieces',len(R))
def reset():
    print(subprocess.run([T+'qcedlcmdhelper.exe','-p',port(),'-m','xml','-f',X+'power_reset.xml'],capture_output=True,text=True,cwd=W,timeout=30).stdout[-200:])
if __name__=='__main__':
    c,a=sys.argv[1],sys.argv[2:]
    {'enter':enter,'mft':mft,'reset':reset}[c]() if c in('enter','mft','reset') else find(a) if c=='find' else [get(int(x)) for x in a]
