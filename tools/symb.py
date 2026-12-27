# reads samp.exe output, names the addresses.  python3 symb.py < samples      (run in WSL)
import sys,re,subprocess,collections,glob,os
H=os.path.expanduser('~/wintc'); S=glob.glob(H+'/llvm-mingw*/bin/llvm-symbolizer')[0]
F={'d3d12core.dll':H+'/build-d3d12-arm64/libs/d3d12core/d3d12core.dll','d3d12.exe':H+'/build-d3d12-arm64/tests/d3d12.exe','nxvk.dll':H+'/build/src/freedreno/vulkan/libvulkan_freedreno.dll'}
t=sys.stdin.read(); m={}
for f,p in F.items():
    a=sorted(set(re.findall(re.escape(f)+r'\+([0-9a-f]+)',t)))
    if a and os.path.exists(p):
        o=subprocess.run([S,'--relative-address','--obj='+p,'-f','-s','--no-inlines']+['0x'+x for x in a],capture_output=True,text=True).stdout.strip().split('\n\n')
        for x,y in zip(a,o): m[f+'+'+x]=f.split('.')[0]+'!'+y.split('\n')[0]
idle=re.compile(r'^\s*\d+ \d+ ntdll\.dll\+(2e74|2ea4|1044)')
top=collections.Counter(); two=collections.Counter()
for l in t.splitlines():
    q=re.match(r'\s*(\d+) (\d+) (.*)',l)
    if not q or 'samples' in l: print(l[:200]); continue
    if idle.match(l): continue
    p=[m.get(x.strip(),x.strip()) for x in q[3].split('<')]; n=int(q[1])
    top[p[0]]+=n; own=[x for x in p if '!' in x]; two[' < '.join(dict.fromkeys(own[:4]))]+=n
print('-- innermost'); [print('%5d %s'%(n,k)) for k,n in top.most_common(16)]
print('-- our code'); [print('%5d %s'%(n,k[:230])) for k,n in two.most_common(22)]
