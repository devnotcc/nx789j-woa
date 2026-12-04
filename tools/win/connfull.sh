#!/usr/bin/env bash
# connfull.sh [reg=value ...]: deploy package, reinstall, plain reboot, connect run, watch until ConnectStatus final
cd /c/zte/woa-redmagic; S="-o BatchMode=yes -o ConnectTimeout=30"; H=nx@PHONE_IP; P=wifi/drv/package; L=live/wifi_mode9/$(date +%H%M).log
timeout 90 scp -q $S $P/nxpeach.sys $P/nxpeach.inf $P/nxpeach.cat $H:C:/peach-stage1/package03/ 2>/dev/null
timeout 240 ssh $S $H "powershell -ExecutionPolicy Bypass -File C:/peach-stage1/peach_reinstall.ps1 -Mode 3" >/dev/null 2>&1
timeout 60 ssh $S $H "pnputil /enum-drivers" 2>/dev/null | grep -A4 nxpeach.inf | grep -i version
timeout 30 ssh $S $H "shutdown /r /t 2" 2>/dev/null; sleep 45
for i in $(seq 1 24); do timeout 15 ssh -o BatchMode=yes -o ConnectTimeout=10 $H "echo up" 2>/dev/null | grep -q up && { echo "back after ~$((45+i*10))s"; break; }; sleep 10; done
(timeout 700 bash tools/win/connrun.sh ConnectHoldSeconds=30 "$@" > $L 2>&1 &); sleep 60
for i in $(seq 1 40); do st=$(timeout 20 ssh -o BatchMode=yes -o ConnectTimeout=10 $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^(ConnectPhase|ConnectStatus|Connect4WayStep|ConnectEapolRx|ConnectEapolTx)$'" 2>/dev/null | tr '\n' ' '); echo "$(date +%H:%M:%S) $st"; echo "$st" | grep -q "ConnectStatus = [0-9]" && ! echo "$st" | grep -q "ConnectStatus = 0x103" && break; sleep 10; done
