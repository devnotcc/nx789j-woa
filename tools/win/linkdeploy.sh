#!/usr/bin/env bash
# linkdeploy.sh: copy wifi/drv/package to the phone and reinstall nxpeach (then run linkrun.sh, which reboots first)
cd /c/zte/woa-redmagic; S="-o BatchMode=yes -o ConnectTimeout=30"; H=nx@PHONE_IP; P=wifi/drv/package
timeout 90 scp -q $S $P/nxpeach.sys $P/nxpeach.inf $P/nxpeach.cat $H:C:/peach-stage1/package03/ 2>/dev/null
timeout 240 ssh $S $H "powershell -ExecutionPolicy Bypass -File C:/peach-stage1/peach_reinstall.ps1 -Mode 3" >/dev/null 2>&1
timeout 60 ssh $S $H "pnputil /enum-drivers" 2>/dev/null | grep -A4 nxpeach.inf | grep -i version
