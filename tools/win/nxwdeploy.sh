#!/usr/bin/env bash
# nxwdeploy.sh: copy wifi/nxwlan/package to the phone and update the root\nxwlan device driver
cd /c/zte/woa-redmagic; S="-o BatchMode=yes -o ConnectTimeout=30"; H=nx@PHONE_IP; P=wifi/nxwlan/package
timeout 90 scp -q $S $P/nxwlan.sys $P/nxwlan.inf $P/nxwlan.cat $H:C:/peach-stage1/nxwlan/ 2>/dev/null
timeout 180 ssh $S $H "cd C:\peach-stage1\nxwlan; .\devcon.exe update nxwlan.inf root\nxwlan" 2>&1 | tail -2
timeout 60 ssh $S $H "pnputil /enum-drivers" 2>/dev/null | grep -A4 nxwlan.inf | grep -i version
