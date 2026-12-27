"""Shorter waits in the boot app (UsbHostPeachAdsp.efi -> UsbHostFast.efi): ADSP watch 4 x 5 s -> 4 x 1.5 s (must stay well above 3 s in all: the firmware drops its
proxy votes then, "Set timer for unvoting subsysid=1 delay=3000ms"; with 2 s the PCIe bring-up ran into that and the phone hung, 2026-12-27), USB host watch 2 x 2 s -> 2 x 0.5 s.
They were only for watching; nothing else depends on them. Changes the constants of the Stall calls, nothing else."""
import struct,os
d=os.path.dirname(os.path.abspath(__file__)); b=bytearray(open(d+'/UsbHostPeachAdsp.efi','rb').read())
def find(v):                                 # MOVZ rd,#lo + MOVK rd,#hi,lsl 16, close together
    out=[]
    for i in range(0x1000 if len(b)>0x1000 else 0,len(b)-4,4):
        w=struct.unpack_from('<I',b,i)[0]
        if w&0x7FE00000!=0x52800000 or (w>>5&0xFFFF)!=(v&0xFFFF): continue
        for j in range(i+4,min(i+40,len(b)-4),4):
            x=struct.unpack_from('<I',b,j)[0]
            if x&0x7FE00000==0x72A00000 and x&31==w&31 and (x>>5&0xFFFF)==v>>16: out.append((i,j)); break
    return out
for old,new in ((5000000,1500000),(2000000,500000)):
    f=find(old); print(old,'->',new,[(hex(i),hex(j)) for i,j in f]); assert len(f)>=1 and len(f)==1
    for i,j in f:
        for o,p in ((i,new&0xFFFF),(j,new>>16)):
            w=struct.unpack_from('<I',b,o)[0]; struct.pack_into('<I',b,o,w&~(0xFFFF<<5)|p<<5)
open(d+'/UsbHostFast.efi','wb').write(b)
