# band levels over time: bands.py <wav> [step s]
import sys,wave,array,math
try: import numpy as np
except ImportError: sys.exit('no numpy')
w=wave.open(sys.argv[1]); r=w.getframerate(); a=np.array(array.array('h',w.readframes(w.getnframes()))[::w.getnchannels()],float); st=float(sys.argv[2]) if len(sys.argv)>2 else .5
b=[20,100,300,600,1000,1500,2500,4000,6000,8000,12000,16000,20000,24000]; print(' time '+' '.join('%6d'%x for x in b[:-1]))
n=int(st*r)
for i in range(0,len(a)-n+1,n):
    x=a[i:i+n]; f=np.abs(np.fft.rfft((x-x.mean())*np.hanning(n)))**2; q=np.fft.rfftfreq(n,1/r); k=2/(n*n*0.375)
    print('%5.1f '%(i/r)+' '.join('%6.1f'%math.sqrt(k*f[(q>=l)&(q<h)].sum()) for l,h in zip(b,b[1:])))
