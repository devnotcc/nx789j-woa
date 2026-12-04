#!/usr/bin/env bash
# linkrun.sh [noreboot] [Reg=value ...]: (plain reboot,) set nxpeach Parameters, arm mode 10 (link), reboot,
# watch until link-up / final status, wait 60 s, print adapter + link diagnostics (no full addresses).
cd /c/zte/woa-redmagic; S="-o BatchMode=yes -o ConnectTimeout=20"; H=nx@PHONE_IP
K='HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'; F='quantum\|store now\|pq\|upgraded'
q() { timeout 60 ssh $S $H "$@" 2>&1 | grep -v -i "$F"; }
NR=0; REGS=()
for a in "$@"; do
  if [ "$a" = noreboot ]; then NR=1; else REGS+=("$a"); fi
done
if [ $NR = 0 ]; then q "shutdown /r /t 2" >/dev/null; bash tools/win/peach.sh wait || exit 1; fi
q "reg delete $K /v ConnectStatus /f" >/dev/null
for kv in LineGsiv=0 HttMgmtMirror=0 "${REGS[@]}"; do
  q "reg add $K /v ${kv%%=*} /t REG_DWORD /d ${kv#*=} /f" >/dev/null
done
timeout 200 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/m10_arm.ps1 -Mode 10" 2>&1 | grep -i mismatch
bash tools/win/peach.sh wait || exit 1
for i in $(seq 1 40); do
  st=$(q "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^(ConnectPhase|ConnectStatus|QmiNtStatus)$'" | tr '\n' ' ')
  echo "$(date +%T) $st"
  if echo "$st" | grep -q -e "link-up" -e "ConnectStatus = [0-9]" -e "QmiNtStatus = [1-9]"; then break; fi
  sleep 8
done
sleep 60
q "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/wlanstat.ps1"
q "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^(Connect(DeauthReason|Beacons|BeaconMiss)|LinkTxType|LinkUpBeacons|DpTxLast)$'"
