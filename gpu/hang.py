# reads hang-<n>.bin written by nxgpu (HangLog=1): python hang.py <file> [words around]
import struct,sys
d=open(sys.argv[1],'rb').read(); W=struct.unpack('<%dI'%(len(d)//4),d); h=W[:256]
print('ver %x ms %d hung job %x last %x asid %x mhz %d temp %d ring %x, waited %d ms, program %s'%(h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8],h[9],d[48:63].split(b'\0')[0].decode(errors='replace')))
R=[0x12,0x13,0x15,0x16,0x18,0x1A,0x1C,0x1E,0x6A,0x806,0x807,0x80A,0x8B5,0x812]
print(' '.join('%x=%x'%(r,h[16+i]) for i,r in enumerate(R)))
B=[(23,'GPU'),(21,'SLICE'),(20,'CP_SLICE'),(14,'UNSLICE_TOP'),(13,'UFC'),(12,'HLSQ'),(11,'VSC'),(10,'UCHE'),(9,'VPC'),(8,'PC'),(7,'CMP'),(6,'DCMP'),(5,'VBIF'),(2,'CP')]
print('busy:',' '.join(n for b,n in B if h[16]>>b&1))
P=[]
for p in range(2):
    v=h[32+p*32:]; g=lambda i:v[i]|v[i+1]<<32
    print('%s: hwfault %x int %x protect %x'%(('BR','BV')[p],v[0],v[1],v[2]))
    for l,n in enumerate(('IB1','IB2','IB3','SDS','MRB')):
        b,rem,init=g(3+4*l),v[5+4*l],v[6+4*l]; print('   %s base %x left %x of %x'%(n,b,rem,init)); P.append((p<<8|l,b,rem,init))
n=h[96]; ibs=[(h[100+3*i]|h[101+3*i]<<32,h[102+3*i]) for i in range(n)]
print('ibs of the job:',' '.join('%x/%x'%x for x in ibs))
OP={0x10:'NOP',0x3f:'IB',0x57:'IB_CHAIN',0x26:'WFI',0x46:'EVENT_WRITE',0x70:'WAIT_REG_MEM?',0x3c:'WAIT_REG_MEM',0x38:'DRAW_INDX_OFFSET',0x28:'DRAW_INDIRECT',0x33:'EXEC_CS',0x43:'SET_DRAW_STATE',0x30:'LOAD_STATE6_GEOM',0x34:'LOAD_STATE6_FRAG',0x36:'LOAD_STATE6',0x17:'THREAD_CONTROL',0x65:'SET_MARKER',0x3d:'MEM_WRITE',0x73:'MEM_TO_MEM',0x3e:'REG_TO_MEM',0x42:'MEM_TO_REG',0x13:'WAIT_FOR_ME',0x14:'WAIT_MEM_GTE',0x2c:'BLIT',0x63:'SET_BIN_DATA5',0x64:'SET_BIN5_OFFSET',0x40:'SKIP_IB2',0x1d:'SET_VIS_OVR',0x47:'COND_REG_EXEC',0x45:'COND_WRITE5',0x59:'BARRIER',0x5c:'CONTEXT_REG_BUNCH',0x39:'REG_TEST',0x68:'RESOURCE_LIST',0x75:'BV_BR_COUNT',0x5d:'MODIFY_TS',0x6d:'WAIT_TS',0x6e:'?6e',0x76:'CCHE_INV',0x7f:'REG_WR'}
def dec(w,base,at,lo,hi):
    i=0
    while i<len(w):
        x=w[i]; t=x>>28
        if t==4: c=x&0x7f; s='reg %05x = %s'%(x>>8&0x3ffff,' '.join('%x'%y for y in w[i+1:i+1+min(c,8)]))
        elif t==7: c=x&0x3fff; o=x>>16&0x7f; s='%s(%x) %s'%(OP.get(o,'op'),o,' '.join('%x'%y for y in w[i+1:i+1+min(c,10)]))
        else: c=0; s='? %08x'%x
        if lo<=i<=hi or (lo<=i+c<=hi): print('  %s %5x: %s'%('>>' if i<=at<=i+c else '  ',i,s))
        i+=1+c
a=256; N=int(sys.argv[2]) if len(sys.argv)>2 else 60
while a+4<=len(W):
    t,l,hi,c=W[a:a+4]; va=l|hi<<32; w=W[a+4:a+4+c]; a+=4+c
    if t&0x7fffffff not in [q[0] for q in P]: break
    q=[q for q in P if q[0]==(t&0x7fffffff)][0]; at=q[3]-q[2]
    print('--- %s level %d at %x: %x words%s, reader at word %x'%(('BR','BV')[t>>8&1],t&255,va,c,' NOT FOUND' if t>>31 else '',at)); dec(w,va,at,at-N,at+N//2)
