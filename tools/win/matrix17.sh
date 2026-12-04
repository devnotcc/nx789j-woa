#!/usr/bin/env bash
# matrix17.sh: run the 0.17 switch matrix, one switch per run; summary per run (no SSIDs)
cd /c/zte/woa-redmagic
S="-o BatchMode=yes -o ConnectTimeout=30"; H=nx@PHONE_IP
BASE="HttMgmtMirror=0 ScanBand=0 ScanRepeat=1 ScanHwModeId=1 ScanSetAntenna=0 ScanCountry=21333 ScanDiagStart=0 QmiHostCapMlo=0"
DEF="QmiAntennaSwitch=0 QmiAntennaGrant=0 QmiBoardIdOverride=4294967295 QmiBoardAssetOverride=4294967295 QmiHostCapAux=0 WmiCoexBtcMode=4294967295"
for run in "$@"; do
  name=${run%%:*}; set=${run#*:}; [ "$set" = "$run" ] && set=""
  echo "===== $name ($set) $(date +%H:%M:%S)"
  timeout 300 bash tools/win/scanrun.sh $BASE $DEF $set 2>&1 | grep -E 'ScanPhase|MgmtSeen =|ScanBssCount|FramesByBand|MhiEnd|^ *[25][0-9]{3} ' | sed 's/^ *//' | tr '\n' ';'; echo
  timeout 60 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^(QmiNtStatus|QmiPhase|QmiCal(DoneCount|Reused|WaitMs|OffStatus)|QmiHostCalDone|QmiEffectiveRestartMethod|QmiRestart.*|.*SecondPhase|QmiSecond.*Status|QmiSecondMemCount|QmiCalFirstMemCount)$'" 2>/dev/null | grep -v '^\s*$' | tr -s ' ' | tr '\n' ';'; echo
  timeout 60 ssh $S $H "powershell -NoProfile -ExecutionPolicy Bypass -File C:/peach-stage1/regfind.ps1 '^ScanDiagText$'" 2>/dev/null > live/wifi_mode8/m17/$name.txt
done
echo MATRIX-DONE
