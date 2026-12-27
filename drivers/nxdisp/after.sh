#!/usr/bin/env bash
# On the PC, after a stuck start: screen mode off first, then the log and the newest dump.  usage: after.sh [nx|nxusb]
H=${1:-nx}; cd /c/zte/woa-redmagic/live/dumps || exit 1
timeout 25 ssh $H 'Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxdisp\Parameters Mode 1 -Type DWord; Write-VolumeCache C; "boot " + (gcim Win32_OperatingSystem).LastBootUpTime; Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxdisp\Parameters | % {"Mode $($_.Mode) Tries $($_.Tries) Vot $($_.Vot) Hpd $($_.Hpd)"}; Get-PnpDevice -InstanceId "ACPI\NXGP0001\0" | % {"$($_.Status) $($_.Problem)"}; gc C:\Windows\Temp\nxdisp.log | select -Last 110' 2>&1 | grep -v CLIXML | cut -c1-170
D=$(timeout 15 ssh $H '(ls C:\Windows\Minidump | sort LastWriteTime | select -Last 1).Name' 2>/dev/null | tr -d '\r' | grep dmp)
[ -f "$D" ] || timeout 25 scp -q "$H:C:/Windows/Minidump/$D" . ; echo "== $D"; python triage.py "$D" | grep -v "^\['"
