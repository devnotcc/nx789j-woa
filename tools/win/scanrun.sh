# scanrun.sh [reg=value ...] : arm nxpeach mode 8 with extra DWORD params, reboot, wait, print scan summary (no SSIDs)
S="-o BatchMode=yes -o ConnectTimeout=20"; H=nx@PHONE_IP; F='quantum\|store now\|pq\|upgraded'
K='HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
for kv in LineGsiv=0 "$@"; do timeout 60 ssh $S $H "reg add $K /v ${kv%%=*} /t REG_DWORD /d ${kv#*=} /f" 2>&1 | grep -v -i "$F" | grep -v 'completed successfully'; done
timeout 200 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/m10_arm.ps1 -Mode 8" 2>&1 | grep -v -i "$F" | grep -i 'mismatch'
bash /c/zte/woa-redmagic/tools/win/peach.sh wait || exit 1
for i in $(seq 1 50); do timeout 60 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^ScanPhase$'" 2>/dev/null | grep -q 'ScanPhase = scan-complete\|error\|fail\|stop' && break; sleep 5; done
timeout 120 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^(MhiEndMhiStatus|WmiPhase|HttMgmtMirrorEffective|ScanBandEffective|ScanPhase|ScanNtStatus|ScanCompleted|ScanMgmtSeen|ScanDpMgmtSeen|ScanDpMgmtRejected|ScanBssCount|ScanBssByBand|ScanAcceptedByBand|ScanFramesByBand|ScanLastFrequency)$'" 2>&1 | grep -v -i "$F" | cut -c1-200
timeout 120 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^ScanList$'" 2>&1 | grep -v -i "$F" | grep -o -E ' (2[0-9]{3}|5[0-9]{3}) +-[0-9]+ +[A-Z0-9/a-z]+' | awk '{print $1, $2, $3}' | sort -n
