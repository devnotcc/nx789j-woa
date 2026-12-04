#!/usr/bin/env bash
# linknet.sh [linkrun args]: linkrun, then internet test over NX Wi-Fi + TX histogram (addresses masked)
cd /c/zte/woa-redmagic; S="-o BatchMode=yes -o ConnectTimeout=20"; H=nx@PHONE_IP; F='quantum\|store now\|pq\|upgraded'
bash tools/win/linkrun.sh "$@"
for s in nettest txhist wlanstat; do
  timeout 150 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/$s.ps1" 2>&1 | grep -v -i "$F" | sed -E 's/[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+/x.x.x.x/g'
done
