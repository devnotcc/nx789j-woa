# peach.sh push|boot [args]|wait|get <name>
S="-o BatchMode=yes -o ConnectTimeout=20 -o ServerAliveInterval=8"; H=nx@PHONE_IP
f() { grep -a -v -i 'quantum\|store now\|openssh.com/pq\|upgraded'; }
run() { timeout 300 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/$*" 2>&1 | f; }
case $1 in
  push) timeout 90 scp $S /c/zte/woa-redmagic/tools/win/peach_boot.ps1 /c/zte/woa-redmagic/tools/win/peach_get.ps1 $H:C:/peach-stage1/ 2>&1 | f ;;
  boot) shift; run peach_boot.ps1 "$@" ;;
  get) run peach_get.ps1 "$2" ;;
  wait) sleep 45; for i in $(seq 1 60); do u=$(timeout 25 ssh $S $H '[int]([Environment]::TickCount/1000)' 2>/dev/null | tr -d '\r' | grep -E '^[0-9]+$'); [ -n "$u" ] && [ "$u" -lt 600 ] && { echo "back, uptime $u s at $(date +%T)"; exit 0; }; sleep 10; done; echo "NOT BACK after timeout at $(date +%T)"; exit 1 ;;
esac
