# deploy.sh <name> ["K=V;K=V"] [keep] : copy signed driver + deploy.ps1 to the phone and run it
N=$1; o="-o BatchMode=yes -o ConnectTimeout=20"; H=nx@PHONE_IP; D=/c/zte/woa-redmagic/drivers
A=""; [ -n "${2:-}" ] && A="-Set '$2'"; [ -n "${3:-}" ] && A="$A -Keep"
scp $o -q $D/$N/$N.sys $D/deploy.ps1 $H:C:/Windows/Temp/ 2>/dev/null
ssh $o $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/Windows/Temp/deploy.ps1 -Name $N $A" 2>&1 | grep -v "post-quantum\|store now\|upgraded"
