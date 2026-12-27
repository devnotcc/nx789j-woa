#!/usr/bin/env bash
# go.sh ["install args"]: builds, signs and installs nxaudio on the phone
cd /c/zte/woa-redmagic/ui/audio
MSYS_NO_PATHCONV=1 wsl -u dev -e bash -lc 'bash /mnt/c/zte/woa-redmagic/ui/audio/mk.sh 2>&1 | grep -A6 "error\|warning\|nxaudio.sys"' 2>&1 | tr -d '\000' | tee /tmp/nxa.txt; grep -q error /tmp/nxa.txt && exit 1
v=$(grep -o 'define VER "[0-9.]*' nxaudio/nxaudio.cpp | cut -d'"' -f2); sed -i "s/^DriverVer.*/DriverVer   = 12\/27\/2026,$v.$(( ($(date +%s) % 86400) / 2 ))/" nxaudio/nxaudio.inf
cp nxaudio/nxaudio.sys nxaudio/nxaudio.inf nxaudio/package/; powershell -NoProfile -ExecutionPolicy Bypass -File nxaudio/Package.ps1 2>&1 | grep -c "Successfully signed"
scp -q nxaudio/package/* nxaudio/install.ps1 nx:C:/peach-stage1/nxaudio/ && timeout 80 ssh nx "powershell -ExecutionPolicy Bypass -File C:/peach-stage1/nxaudio/install.ps1 $1" | grep -av CLIXML
