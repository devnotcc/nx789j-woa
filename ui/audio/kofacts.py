# reads pin functions and clock register offsets out of the stock pinctrl-sun.ko / gcc-sun.ko
import sys,struct,subprocess

class E:
    def __init__(self,p):
        d=self.d=open(p,'rb').read(); so,=struct.unpack_from('<Q',d,40); n,=struct.unpack_from('<H',d,60)
        self.sh=[struct.unpack_from('<IIQQQQIIQQ',d,so+64*i) for i in range(n)]
        self.syms=[];
        for h in self.sh:
            if h[1]==2:
                st=self.sh[h[6]];
                for o in range(h[4],h[4]+h[5],24):
                    nm,inf,oth,shn,val,sz=struct.unpack_from('<IBBHQQ',d,o); q=st[4]+nm; self.syms.append((d[q:d.index(b'\0',q)].decode(),shn,val,sz))
        self.rel={}
        for h in self.sh:
            if h[1]==4:
                for o in range(h[4],h[4]+h[5],24):
                    a,i,ad=struct.unpack_from('<QQq',d,o); y=self.syms[i>>32]; self.rel[(h[7],a)]=(y[1],y[2]+ad,y[0])
    def sec(self,i):
        h=self.sh[i]; return b'' if h[1]==8 else self.d[h[4]:h[4]+h[5]]
    def sym(self,n): return next(y for y in self.syms if y[0]==n)
d=sys.argv[1]
def res(e,rel,sec,off): return e.rel.get((sec,off))
def cstr(e,sec,off):
    b=e.sec(sec); return b[off:b.index(b'\0',off)].decode()
e=E(d+'/pinctrl-sun.ko'); rel=None
_,fs,fo,fz=e.sym('sun_functions')
names=[]
for o in range(0,fz,8):
    r=res(e,rel,fs,fo+o)
    if r:
        try: names.append((o,cstr(e,r[0],r[1]) if isinstance(r[0],int) else '?'))
        except Exception as x: pass
real=[(o,n) for o,n in names if n.isprintable() and len(n)>1]
step=min(b-a for (a,_),(b,_) in zip(real,real[1:]));
idx={o//step:n for o,n in real if o%step==real[0][0]%step}
print('function entry size',step,'count',fz//step)
_,gs,go,gz=e.sym('sun_groups')
first=[]
for o in range(0,gz,8):
    r=res(e,rel,gs,go+o)
    if r:
        try:
            n=cstr(e,r[0],r[1])
            if n.startswith('gpio'): first.append((o,n))
        except Exception: pass
sz=first[1][0]-first[0][0]; print('group size',sz,'count',gz//sz)
data=e.sec(gs)
for o,n in first:
    if n in ('gpio70','gpio71','gpio126','gpio127','gpio128','gpio129'):
        for k in range(o,o+sz,8):
            r=res(e,rel,gs,go+k)
            if r and isinstance(r[0],int):
                b=e.sec(r[0])[r[1]:r[1]+48]; f=struct.unpack('<12I',b.ljust(48,b'\0')[:48])
                if f[0]<400 and f[1]<400 and f[0]!=f[1] or f[0]==0: print(n,'field',k-o,[idx.get(x,x) for x in f])
        print(n,data[go+o:go+o+sz].hex())
e=E(d+'/gcc-sun.ko')
for c in ('gcc_qupv3_i2c_core_clk','gcc_qupv3_i2c_s3_clk','gcc_qupv3_i2c_s_ahb_clk','gcc_qupv3_i2c_s3_clk_src'):
    y=e.sym(c); b=e.sec(y[1])[y[2]:y[2]+y[3]]
    print(c,[(i*4,hex(v)) for i,v in enumerate(struct.unpack('<%dI'%(len(b)//4),b)) if v])
