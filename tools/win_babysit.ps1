# Drive Windows setup through its reboots: each time the UEFI (fastboot SunUEFI) reappears, open the shell and relaunch
# bootmgfw with KEP armed (WdtArm 0 = ReadyToBoot + watchdog off).  -FlashWin first writes a fresh carve\win.simg.
#   .\win_babysit.ps1 [-FlashWin] [-Max 6] [-Tag run1]
param([switch]$FlashWin, [int]$Max = 6, [string]$Tag = 'babysit')
$L = "C:\zte\woa-redmagic\live\$Tag"; New-Item -ItemType Directory -Force $L | Out-Null
function Log($m) { $line = "$(Get-Date -f HH:mm:ss) $m"; $line; Add-Content "$L\babysit.log" $line }
function WaitUefi([int]$sec) {
  $t = Get-Date
  while (((Get-Date) - $t).TotalSeconds -lt $sec) {
    if ((fastboot devices 2>$null) -match 'fastboot') { return $true }
    if ([System.IO.Ports.SerialPort]::GetPortNames() -contains 'COM3') { Start-Sleep 3; if ((fastboot devices 2>$null) -match 'fastboot') { return $true } }
    Start-Sleep 2
  }
  return $false
}
Log "waiting for UEFI"
if (-not (WaitUefi 3600)) { Log "UEFI never appeared"; exit 1 }
if ($FlashWin) {
  Log "flashing fresh win.simg"
  fastboot flash win C:\zte\woa-redmagic\carve\win.simg 2>&1 | Select -Last 3 | % { Log $_ }
  fastboot reboot 2>&1 | Out-Null; Start-Sleep 15
  if (-not (WaitUefi 300)) { Log "UEFI not back after flash"; exit 1 }
}
for ($i = 1; $i -le $Max; $i++) {
  Log "launch #$i"
  fastboot oem shell 2>&1 | Out-Null; Start-Sleep 6
  python C:\zte\woa-redmagic\tools\win_try.py COM3 "$L\serial$i.log" 0 2>&1 | Select -Last 2 | % { Log $_ }
  Start-Sleep 30
  if (-not (WaitUefi 5400)) { Log "no UEFI within 90 min after launch #$i (Windows stayed up or hung)"; exit 0 }
  Log "UEFI back after launch #$i (Windows rebooted)"
}
Log "max launches reached"
