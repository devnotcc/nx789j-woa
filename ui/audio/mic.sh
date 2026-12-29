#!/usr/bin/env bash
# mic.sh <step> ["Name=value ..."] : copies nxmic to the phone, runs one step, prints its log
cd /c/zte/woa-redmagic/ui/audio
[ -n "$NOCOPY" ] || { powershell -NoProfile -ExecutionPolicy Bypass -File ../../drivers/sign.ps1 'C:\zte\woa-redmagic\ui\audio\nxmic\nxmic.sys' | grep -i error; scp -q nxmic/nxmic.sys nx:C:/peach-stage1/; }
S=""; for a in $2; do S="$S Set-ItemProperty \$k ${a%%=*} ${a##*=} -Type DWord;"; done
timeout ${3:-60} ssh nx "sc.exe stop nxmic | Out-Null; Start-Sleep -m 300; Copy-Item C:\\peach-stage1\\nxmic.sys C:\\Windows\\System32\\drivers\\nxmic.sys -Force; \$k='HKLM:\\SYSTEM\\CurrentControlSet\\Services\\nxmic'; if (!(Test-Path \$k)) { sc.exe create nxmic type= kernel start= demand binPath= system32\\drivers\\nxmic.sys | Out-Null }; Set-ItemProperty \$k Step $1 -Type DWord; $S Write-VolumeCache C; \$n=0; \$l='C:\\Windows\\Temp\\nxmic.log'; if (Test-Path \$l) { \$n=(gc \$l).Count }; \$o=sc.exe start nxmic; if (\$LASTEXITCODE) { \$o }; sc.exe stop nxmic | Out-Null; gc \$l | select -Skip \$n" | grep -av CLIXML
