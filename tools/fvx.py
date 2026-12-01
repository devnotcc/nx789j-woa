# extract PE32/DEPEX + UI names from FVs embedded in a Qualcomm uefi.elf
import sys,os,hashlib,uefi_firmware
from uefi_firmware.uefi import FirmwareVolume
data=open(sys.argv[1],"rb").read(); out=sys.argv[2]; os.makedirs(out,exist_ok=True)
idx=0;res=[]
def walk(o,name=None,depth=0):
    global idx
    n=getattr(o,"name",None) if hasattr(o,"name") else None
    for c in o.iterate_objects(False) if False else []: pass
pos=0
while True:
    j=data.find(b"_FVH",pos)
    if j<0: break
    start=j-40; pos=j+4
    fv=FirmwareVolume(data[start:])
    if not fv.valid_header: continue
    fv.process()
    def rec(obj,ui=None):
        kids=getattr(obj,"objects",[]) or []
        # find UI name
        for k in kids:
            if getattr(k,"type",None)==0x15:
                try: ui=k.data.decode("utf-16le").rstrip("\0")
                except: pass
        for k in kids:
            t=getattr(k,"type",None)
            if t in (0x10,0x13) and ui:
                ext="efi" if t==0x10 else "depex"
                p=f"{out}/{ui}.{ext}"
                if not os.path.exists(p):
                    open(p,"wb").write(k.data); res.append((ui,ext,len(k.data),hashlib.sha256(k.data).hexdigest()))
            rec(k,ui if t not in (None,) else ui)
    for f in fv.objects: rec(f)
for r in sorted(res): print(*r)
