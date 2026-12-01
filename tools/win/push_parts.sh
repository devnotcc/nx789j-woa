#!/usr/bin/env bash
# Git Bash (Windows).  Stream esp.img / win.img (built in WSL by parts_from_vhdx.sh) into the phone's carved partitions
# while Android runs (root), then verify by hash.  Writes ONLY by-name/esp and by-name/win, and refuses unless both
# exist with exactly the carved sizes.
#   push_parts.sh [wsl-dir-with-images]      (default ~/woa/winparts inside WSL)
# Notes: `adb exec-in` returns when stdin is sent, NOT when the phone finished -> wait for a done-marker.
#        toybox dd has no iflag=fullblock (not needed: sequential writes).
set -euo pipefail
export MSYS_NO_PATHCONV=1
D="${1:-/home/dev/woa/winparts}"; T=/data/local/tmp/nxwoa
sz() { adb shell "su -c 'blockdev --getsize64 /dev/block/by-name/$1 2>/dev/null'" | tr -d '\r'; }
[[ "$(sz esp)" == $((131072*4096)) ]]   || { echo "phone esp missing/wrong size - carve first"; exit 1; }
[[ "$(sz win)" == $((26214651*4096)) ]] || { echo "phone win missing/wrong size - carve first"; exit 1; }
adb shell "mkdir -p $T"
for p in esp win; do
  bytes=$(wsl -e stat -c %s "$D/$p.img" | tr -d '\r')
  want=$(wsl -e grep " $p.img" "$D/sha256.txt" | cut -d' ' -f1)
  echo "== $p: $bytes bytes, want $want"
  adb shell "rm -f $T/$p.done"
  wsl -e gzip -1 -c "$D/$p.img" | adb exec-in "su -c 'zcat | dd of=/dev/block/by-name/$p bs=4194304 conv=fsync 2>$T/$p.log; echo \$? > $T/$p.done'"
  until adb shell "cat $T/$p.done 2>/dev/null" | grep -q .; do sleep 2; done
  [[ "$(adb shell "cat $T/$p.done" | tr -d '\r')" == 0 ]] || { echo "$p dd failed:"; adb shell "cat $T/$p.log"; exit 1; }
  got=$(adb shell "su -c 'head -c $bytes /dev/block/by-name/$p | sha256sum'" | cut -d' ' -f1 | tr -d '\r')
  [[ "$want" == "$got" ]] && echo "$p verified" || { echo "$p HASH MISMATCH got $got"; exit 1; }
  adb shell "rm -f $T/$p.done $T/$p.log"
done
