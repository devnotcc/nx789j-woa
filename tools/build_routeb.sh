#!/usr/bin/env bash
# Route B: build nx789j UEFI (combined layout) + ported piano selector, wrap the ORIGINAL boot_a into Combined BOOT,
# and verify the restore round-trip. Output: /mnt/c/zte/woa-redmagic/out/boot_a-combined.img  (WSL, clang-19)
set -euo pipefail
WR=/mnt/c/zte/woa-redmagic
export PATH=/usr/lib/llvm-19/bin:$PATH CLANG_BIN=/usr/lib/llvm-19/bin/
MODE="${1:-DEBUG}"
ORIG="${ORIG:-$WR/edl/orig_boot_a.img}"          # original stock-layout boot_a (EvoX+KSU), sha 4c2a9c92...
REPACK="$HOME/woa/routeb/boot-repack-host"

echo "== UEFI (combined layout)"
NX789J_LAYOUT=combined bash "$WR/tools/build_nx789j.sh" "$MODE" > "$HOME/woa/nx789j-combined.log" 2>&1 \
  || { tail -30 "$HOME/woa/nx789j-combined.log"; exit 1; }
grep -E "^\[nx789j\]" "$HOME/woa/nx789j-combined.log"

echo "== selector"
make -s -C "$WR/routeb/selector" OUT=out >/dev/null
python3 - "$WR/routeb/selector" <<'EOF'
import sys,subprocess
d=sys.argv[1]; b=open(d+"/out/bootselect.bin","rb").read(); b+=bytes((-len(b))%16)
open(d+"/bootselect-padded.bin","wb").write(b)
nm=subprocess.check_output(["llvm-nm",d+"/out/bootselect.elf"],text=True)
sym={l.split()[2]:int(l.split()[0],16) for l in nm.splitlines() if len(l.split())==3}
open(d+"/layout.env","w").write(f"MEM={sym['__image_end']}\nMETA={sym['bootselect_metadata']}\n")
print("selector",len(b),"memory",sym['__image_end'],"metadata",sym['bootselect_metadata'])
EOF
source "$WR/routeb/selector/layout.env"

echo "== repack"
OUTIMG="$WR/routeb/out/boot_a-combined.img"; rm -f "$OUTIMG"
"$REPACK" repack --input "$ORIG" --output "$OUTIMG" --selector "$WR/routeb/selector/bootselect-padded.bin" \
  --selector-memory-bytes "$MEM" --selector-metadata-offset "$META" \
  --shim "$WR/out/combined/shim.bin" --fd "$WR/out/combined/fd.bin" --app "$WR/routeb/app.bin"
echo "== verify restore round-trip"
rm -f /tmp/rb-restored.img
"$REPACK" restore --input "$OUTIMG" --output /tmp/rb-restored.img >/dev/null
a=$(sha256sum < /tmp/rb-restored.img); b=$(sha256sum < "$ORIG"); rm -f /tmp/rb-restored.img
[[ "$a" == "$b" ]] || { echo "RESTORE MISMATCH"; exit 1; }
echo "restore byte-equal to original boot_a: OK"
cp "$OUTIMG" "$WR/out/boot_a-combined.img"; sha256sum "$WR/out/boot_a-combined.img"
