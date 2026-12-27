#!/usr/bin/env bash
# On the PC: copies the package to the phone and installs it.  usage: put.sh <mode>
cd /c/zte/woa-redmagic/drivers/nxdisp
timeout 20 ssh nx 'mkdir C:\peach-stage1\nxdisp -Force | Out-Null' >/dev/null 2>&1
timeout 60 scp -q package/* dev.ps1 nx:C:/peach-stage1/nxdisp/ || exit 1
timeout 100 ssh nx "Write-VolumeCache C; powershell -NoProfile -ExecutionPolicy Bypass -File C:\\peach-stage1\\nxdisp\\dev.ps1 install -Mode ${1:-1}; Write-VolumeCache C" 2>&1 | grep -v CLIXML | tr -d '\000'
# the driver can be fine and the screen still black: does Windows show a desktop?
timeout 14 ssh nx 'Start-Sleep 1; $c = Get-Content C:\Windows\Temp\nxdisp.log -Tail 300 | sls "commit: " | select -Last 1; if ("$c" -match "commit: 0x0" -or !$c) { "screen: BLACK, Windows shows no desktop" } else { "screen: on, " + ("$c" -replace ".*commit: ","") }' | grep screen:
