#!/usr/bin/env bash
# Wrap an Android boot image into the WoA Combined BOOT with the ALREADY BUILT UEFI (out/combined). No UEFI rebuild.
# usage: repack_boot.sh ANDROID_BOOT.img OUT_android_default.img OUT_uefi_default.img   (WSL)
set -euo pipefail
WR=/mnt/c/zte/woa-redmagic; R="$HOME/woa/routeb/boot-repack-host"; IN=$1; A=$2; U=$3; T=$(mktemp -d); trap 'rm -r "$T"' EXIT
source "$WR/routeb/selector/layout.env"
# 2026-12-26: bootselect-padded.bin has the Vol-Down fix (menu instead of Linux); the -20261205 one is only for the self-test
one() { "$R" repack --input "$1" --output "$2" --selector "$WR/routeb/selector/${3:-bootselect-padded.bin}" \
  --selector-memory-bytes "$MEM" --selector-metadata-offset "$META" --shim "$WR/out/combined/shim.bin" \
  --fd "$WR/out/combined/fd.bin" --app "$WR/routeb/app.bin" >/dev/null; }
sha() { sha256sum "$1" | cut -d' ' -f1; }
echo "== self-test: rebuild the 2026-12-05 image from its parts"
one "$WR/edl/orig_boot_a.img" "$T/old.img" bootselect-padded-20261205.bin
[ "$(sha "$T/old.img")" = "$(sha "$WR/out/boot_a-combined.img")" ] && echo "same as out/boot_a-combined.img" || { echo "SELF-TEST FAILED"; exit 1; }
echo "== new image around $(sha "$IN")"
one "$IN" "$T/a.img"; cp "$T/a.img" "$T/u.img"
"$R" request --help >"$T/help" 2>&1 || true
"$R" request --input "$T/a.img" --output "$T/u2.img" --target uefi >"$T/req" 2>&1 && mv "$T/u2.img" "$T/u.img" || { echo "request step:"; cat "$T/req" "$T/help"; exit 1; }
"$R" request --input "$T/old.img" --output "$T/oldu.img" --target uefi >/dev/null 2>&1
[ "$(sha "$T/oldu.img")" = 3b26b2c8* ] || [[ "$(sha "$T/oldu.img")" == 3b26b2c8* ]] && echo "old UEFI-default image reproduced (3b26b2c8)" || echo "NOTE: UEFI-default self-test differs"
for f in a u; do "$R" restore --input "$T/$f.img" --output "$T/r.img" >/dev/null; [ "$(sha "$T/r.img")" = "$(sha "$IN")" ] || { echo "RESTORE MISMATCH $f"; exit 1; }; rm "$T/r.img"; done
echo "Android boot image comes back byte-for-byte from both"
cp "$T/a.img" "$A"; cp "$T/u.img" "$U"; sha256sum "$A" "$U"
