import struct,sys,uuid
img,out,names=sys.argv[1],sys.argv[2],sys.argv[3].split(",")
SS=4096
f=open(img,"rb"); f.seek(SS); h=f.read(92)
assert h[:8]==b"EFI PART",h[:8]
ent_lba,n,esz=struct.unpack("<QII",h[72:88])
f.seek(ent_lba*SS); ents=f.read(n*esz)
for i in range(n):
  e=ents[i*esz:(i+1)*esz]
  if e[:16]==b"\0"*16: continue
  first,last,attr=struct.unpack("<QQQ",e[32:56]); nm=e[56:128].decode("utf-16le").rstrip("\0")
  print(f"{i+1:3} {nm:24} lba {first}-{last} size {(last-first+1)*SS} attr {attr:#x}")
  if nm in names:
    f.seek(first*SS); open(f"{out}/{nm}.img","wb").write(f.read((last-first+1)*SS))
