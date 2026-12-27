#!/usr/bin/env bash
# On the PC: build, sign, install nxgpu on the phone and leave it on at stage 12
cd /c/zte/woa-redmagic/drivers; rm -f nxgpu/nxgpu.sys
MSYS_NO_PATHCONV=1 timeout 60 wsl -u dev -e bash -lc 'cd /mnt/c/zte/woa-redmagic/drivers; bash build.sh nxgpu 2>&1 | tail -30' 2>&1 | tr -d '\000'
[ -f nxgpu/nxgpu.sys ] || exit 1
powershell -NoProfile -ExecutionPolicy Bypass -File sign.ps1 'C:\zte\woa-redmagic\drivers\nxgpu\nxgpu.sys' 2>&1 | tail -1
timeout 30 scp -q nxgpu/{nxgpu.sys,rough.ps1,svc.ps1} nx:C:/peach-stage1/ || exit 1
timeout 30 ssh nx 'sc.exe stop nxgpu | Out-Null; Copy-Item C:\peach-stage1\nxgpu.sys C:\Windows\System32\drivers\nxgpu.sys -Force; Write-VolumeCache C; powershell -NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\svc.ps1 on' | grep -v CLIXML
