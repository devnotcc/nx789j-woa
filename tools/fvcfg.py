import sys,uefi_firmware
from uefi_firmware.uefi import FirmwareVolume
data=open(sys.argv[1],"rb").read(); out=sys.argv[2]
found=0
def rec(o):
    global found
    d=getattr(o,"data",None)
    if isinstance(d,(bytes,bytearray)) and (b"MemoryMap" in d or b"RAM Partition" in d or b"DDR Region" in d) and len(d)<400000 and d[:2]!=b"MZ":
        open(f"{out}/uefiplat{found}.cfg","wb").write(d); found+=1
    for k in getattr(o,"objects",[]) or []: rec(k)
pos=0
while True:
    j=data.find(b"_FVH",pos)
    if j<0: break
    pos=j+4; fv=FirmwareVolume(data[j-40:])
    if fv.valid_header: fv.process(); rec(fv)
print("found",found)
