#!/usr/bin/env bash
# linkdrop.sh: on a running mode-10 link, force a drop (LinkTestDrop=1), watch the driver reconnect and
# Windows re-acquire, then rerun the internet test. No full addresses printed.
cd /c/zte/woa-redmagic; S="-o BatchMode=yes -o ConnectTimeout=20"; H=nx@PHONE_IP; F='quantum\|store now\|pq\|upgraded'
K='HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
q() { timeout 60 ssh $S $H "$@" 2>&1 | grep -v -i "$F"; }
q "reg add $K /v LinkTestDrop /t REG_DWORD /d 1 /f" >/dev/null; echo "$(date +%T) drop requested"
for i in $(seq 1 24); do
  sleep 5
  st=$(q "powershell -NoProfile -Command \"(Get-NetAdapter -Name 'NX Wi-Fi').Status\"; powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^(ConnectPhase|LinkReconnects|LinkLastLoss)$'" | tr '\n' ' ')
  echo "$(date +%T) $st"
done
for s in nettest wlanstat; do
  timeout 150 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/$s.ps1" 2>&1 | grep -v -i "$F" | sed -E 's/[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+/x.x.x.x/g'
done
