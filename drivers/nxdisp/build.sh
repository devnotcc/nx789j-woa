#!/usr/bin/env bash
O=/c/zte/woa-redmagic/gpu/out/nxd3d.dll; [ "$(stat -c %s "$O")" -gt 12000000 ] || { echo "error: nxd3d.dll is half a file (ARM64 only): run gpu/bu64.sh to the end"; exit 1; }
# On the PC: build and sign the nxdisp package (package/).  usage: build.sh [noumd]
set -e; cd /c/zte/woa-redmagic/drivers; P=nxdisp/package; mkdir -p $P; rm -f nxdisp/nxdisp.sys $P/nxdisp.cat
MSYS_NO_PATHCONV=1 timeout 100 wsl -u dev -e bash -lc 'cd /mnt/c/zte/woa-redmagic/drivers; GS=1 LIBS="displib.lib ntstrsafe.lib bufferoverflowfastfailk.lib /mnt/c/zte/woa-redmagic/sdk/pkg/sdkarm64/c/um/arm64/arm64rt.lib" bash build.sh nxdisp 2>&1 | grep -A3 "error\|warning: [^e]\|sys$" | tail -40' 2>&1 | tr -d '\000'
[ -f nxdisp/nxdisp.sys ]
cp nxdisp/nxdisp.sys $P/; cp nxdisp/nxdisp${1:+_$1}.inf $P/nxdisp.inf
cp nxdisp/ACPITABL.dat $P/
# Windows keeps the old files when the version is the same: every build gets its own
sed -i "s|^DriverVer=.*|DriverVer=12/26/2026,2.$(date +%-j).$((10#$(date +%H%M))).$((10#$(date +%S)))|" $P/nxdisp.inf; grep DriverVer $P/nxdisp.inf
cp ../gpu/out/nxd3d.dll ../gpu/out/nxgl.dll $P/; cp ../gpu/out/vulkan_freedreno.dll $P/nxvk.dll; cp ../gpu/out/x64/vulkan-1.dll $P/nxvk64.dll
cp ../gpu/out/x86/{nxd3d32,nxvk32,nxgl32}.dll $P/
powershell -NoProfile -ExecutionPolicy Bypass -File nxdisp/pack.ps1 2>&1 | tail -4
