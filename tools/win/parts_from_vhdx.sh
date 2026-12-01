#!/usr/bin/env bash
# WSL.  VHDX (from build_win_vhdx.ps1) -> sparse raw -> esp.img + win.img (exact partition contents) + sha256s.
#   parts_from_vhdx.sh [/mnt/c/woa-win/nx789j-win.vhdx] [~/woa/winparts]
set -euo pipefail
VHDX="${1:-/mnt/c/woa-win/nx789j-win.vhdx}"; OUT="${2:-$HOME/woa/winparts}"
mkdir -p "$OUT"; RAW="$OUT/disk.raw"
python3 "$(dirname "$0")/vhdx2raw.py" "$VHDX" "$RAW"   # qemu-img rejects 4K-logical-sector VHDX
python3 - "$RAW" "$OUT" <<'EOF'
import struct, sys, uuid, os
raw, out = sys.argv[1:]; SS = 4096
f = open(raw, "rb"); f.seek(SS); h = f.read(92); assert h[:8] == b"EFI PART", "not a 4K GPT"
entlba, n, esz = struct.unpack_from("<QII", h, 72)
f.seek(entlba * SS); ents = f.read(n * esz)
ESP = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B"); MS = uuid.UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")
parts = {}
for i in range(n):
    e = ents[i * esz:(i + 1) * esz]
    if e[:16] == bytes(16): continue
    t = uuid.UUID(bytes_le=e[:16]); first, last = struct.unpack_from("<QQ", e, 32)
    k = "esp" if t == ESP else "win" if t == MS else None
    if k: assert k not in parts; parts[k] = (first, last - first + 1)
assert set(parts) == {"esp", "win"}, parts
assert parts["esp"][1] == 131072, f"ESP must be exactly 131072 sectors, is {parts['esp'][1]}"
assert parts["win"][1] <= 26214651, "win larger than the phone partition"
with open(os.path.join(out, "parts.env"), "w") as o:
    for k, (s, c) in parts.items(): o.write(f"{k.upper()}_START={s}\n{k.upper()}_COUNT={c}\n")
print(parts)
EOF
source "$OUT/parts.env"
dd if="$RAW" of="$OUT/esp.img" bs=4096 skip="$ESP_START" count="$ESP_COUNT" conv=sparse status=none
dd if="$RAW" of="$OUT/win.img" bs=4096 skip="$WIN_START" count="$WIN_COUNT" conv=sparse status=progress
rm -f "$RAW"
# sanity: NTFS with 4096-byte sectors, FAT32 with 4096-byte sectors
python3 - "$OUT" <<'EOF'
import struct, sys
d = sys.argv[1]
w = open(d + "/win.img", "rb").read(512); e = open(d + "/esp.img", "rb").read(512)
assert w[3:11] == b"NTFS    ", "win.img is not NTFS"
print("NTFS bytes/sector", struct.unpack_from("<H", w, 11)[0], "| FAT bytes/sector", struct.unpack_from("<H", e, 11)[0], e[82:90])
assert struct.unpack_from("<H", w, 11)[0] == 4096 and struct.unpack_from("<H", e, 11)[0] == 4096
EOF
( cd "$OUT"; sha256sum esp.img win.img | tee sha256.txt )
# Android sparse images for fh_loader (EDL) -> Windows-visible dir next to the carve XMLs
SIMG=/mnt/c/zte/woa-redmagic/carve
img2simg "$OUT/esp.img" "$SIMG/esp.simg" 4096
img2simg "$OUT/win.img" "$SIMG/win.simg" 4096
ls -l "$SIMG"/esp.simg "$SIMG"/win.simg
