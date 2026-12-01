import sys,os,glob
R=sys.argv[1]; O=sys.argv[2]
alias={"PmicDxeLa":"PmicDxe","SPMIDxe":"SPMI","TLMMDxe":"DALTLMM","QupDxe":"Qup","I2CDxe":"I2C","SPIDxe":"SPI","HWIODxe":"HWIODxeDriver","PlatformInfoDxe":"PlatformInfoDxeDriver","ChipInfoDxe":"ChipInfo","DALSYSDxe":"DALSys","HALIOMMUDxe":"HALIOMMU","XhciPciEmulationDxe":"XhciPciEmulation","GLinkDxe":"GlinkDxe"}
seen=set()
for f in sorted(glob.glob(R+"/**/*.efi",recursive=True)):
    b=os.path.basename(f)[:-4]
    if b.endswith(".patched"): continue
    o=os.path.join(O,alias.get(b,b)+".efi")
    if not os.path.exists(o) or b in seen: continue
    seen.add(b)
    x=open(f,"rb").read(); y=open(o,"rb").read()
    if len(x)!=len(y): print(f"{b:24} SIZE {len(x)} vs {len(y)}"); continue
    d=[i for i in range(len(x)) if x[i]!=y[i]]
    rng=f"{d[0]:#x}-{d[-1]:#x}" if d else "-"
    p=f[:-4]+".patched.efi"
    pinfo=""
    if os.path.exists(p):
        z=open(p,"rb").read()
        pd=[i for i in range(len(x)) if x[i]!=z[i] and i not in (0xd8,0xd9,0xda,0xdb) and i>0x200]
        clash=sum(1 for i in pd if x[i]!=y[i])
        pinfo=f" | patched bytes {len(pd)}, of which differ-in-ours {clash}"
    print(f"{b:24} diffbytes {len(d):6} span {rng}{pinfo}")
