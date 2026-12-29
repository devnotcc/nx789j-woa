import struct,sys
b=open(sys.argv[1] if len(sys.argv)>1 else 'nxseq.raw','rb').read(); R=[struct.unpack_from('<I4B64B',b,i) for i in range(0,len(b)-71,72)]
T=[r[0]/1e6 for r in R]; S=[r[1] for r in R]; H=[r[2] for r in R]; L=[r[3] for r in R]; M=[r[4] for r in R]; C=[r[5:] for r in R]
d=lambda a,b: sum(abs(x-y) for x,y in zip(a,b))/64
print(len(R),'pictures in %.1f s'%(T[-1]-T[0]),'slots',{s:S.count(s) for s in set(S)},'changed while shown',sum(M))
back=[]; lone=[]; jump=[]; same=0; ss=0
for i in range(1,len(R)-1):
    a,b,c=d(C[i],C[i-1]),d(C[i+1],C[i]),d(C[i+1],C[i-1]); same+=a==0; ss+=S[i]==S[i-1]
    if a>4 and b>4 and c<a*0.35 and c<b*0.35: lone.append((round(T[i],2),S[i],H[i],L[i-1],L[i],L[i+1],round(a,1),round(c,1)))
    if i>1 and a>1 and d(C[i],C[i-2])<a*0.35: back.append((round(T[i],2),S[i],round(a,1),round(d(C[i],C[i-2]),1)))
    if abs(L[i]-L[i-1])>12: jump.append((round(T[i],2),L[i-1],L[i]))
print('identical to the one before',same,'same slot twice',ss)
print('single odd pictures',len(lone),lone[:12]); print('goes back to the one before last',len(back),back[:12]); print('brightness jumps',len(jump),jump[:12])
g=sorted(T[i+1]-T[i] for i in range(len(T)-1)); print('time between: median %.1f ms, 95%% %.1f, worst %.0f'%(g[len(g)//2]*1e3,g[int(len(g)*.95)]*1e3,g[-1]*1e3)); print('most common colour share: usual',sorted(H)[len(H)//2],'highest',sorted(H)[-5:])
