#!/usr/bin/env bash
# connrun.sh [reg=value ...] : arm nxpeach mode 9 (WPA2 connect), reboot, wait, print Connect*/Scan*/Qmi summary (no identities)
S="-o BatchMode=yes -o ConnectTimeout=20"; H=nx@PHONE_IP; F='quantum\|store now\|pq\|upgraded'
K='HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
timeout 60 ssh $S $H "reg delete $K /v ConnectStatus /f" >/dev/null 2>&1
for kv in LineGsiv=0 HttMgmtMirror=0 "$@"; do timeout 60 ssh $S $H "reg add $K /v ${kv%%=*} /t REG_DWORD /d ${kv#*=} /f" 2>&1 | grep -v -i "$F" | grep -v 'completed successfully'; done
timeout 200 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/m10_arm.ps1 -Mode 9" 2>&1 | grep -v -i "$F" | grep -i 'mismatch'
bash /c/zte/woa-redmagic/tools/win/peach.sh wait || exit 1
for i in $(seq 1 60); do st=$(timeout 60 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^ConnectStatus$'" 2>/dev/null | grep -o '0x[0-9a-f]*'); [ -n "$st" ] && [ "$st" != "0x103" ] && break; sleep 5; done
timeout 120 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^(Connect(?!Ssid|Bssid).*|ScanPhase|ScanNtStatus|ScanBssCount|ScanFramesByBand|QmiPhase|QmiNtStatus|QmiCalReused|QmiHostCalDone|MhiEndMhiStatus|WmiPhase)$'" 2>&1 | grep -v -i "$F" | cut -c1-220
