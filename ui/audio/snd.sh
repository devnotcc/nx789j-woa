#!/usr/bin/env bash
# snd.sh <step> ["Name=value ..."] : copies nxsnd to the phone, runs one step, prints its log
cd /c/zte/woa-redmagic/ui/audio
[ -n "$NOCOPY" ] || { powershell -NoProfile -ExecutionPolicy Bypass -File ../../drivers/sign.ps1 'C:\zte\woa-redmagic\ui\audio\nxsnd\nxsnd.sys' | grep -i error; scp -q nxsnd/nxsnd.sys nx:C:/peach-stage1/; }
S=""; for a in $2; do S="$S Set-ItemProperty \$k ${a%%=*} ${a##*=} -Type DWord;"; done
timeout ${3:-60} ssh nx "sc.exe stop nxsnd | Out-Null; Start-Sleep -m 300; Copy-Item C:\\peach-stage1\\nxsnd.sys C:\\Windows\\System32\\drivers\\nxsnd.sys -Force; \$k='HKLM:\\SYSTEM\\CurrentControlSet\\Services\\nxsnd'; if (!(Test-Path \$k)) { sc.exe create nxsnd type= kernel start= demand binPath= system32\\drivers\\nxsnd.sys | Out-Null }; Set-ItemProperty \$k Step $1 -Type DWord; $S Write-VolumeCache C; \$n=0; \$l='C:\\Windows\\Temp\\nxsnd.log'; if (Test-Path \$l) { \$n=(gc \$l).Count }; \$o=sc.exe start nxsnd; if (\$LASTEXITCODE) { \$o }; sc.exe stop nxsnd | Out-Null; gc \$l | select -Skip \$n" | grep -av CLIXML
