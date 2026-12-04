# autoarm.ps1 (boot task, SYSTEM): if C:\peach-stage1\autoarm.enabled exists and THIS boot's Wi-Fi link came up
# ("NX Wi-Fi" Up within 4 min), arm mode 10 for the next boot (BhiArm=1 + ESP pcie-once/peach-v2m-once, no reboot).
# A boot that crashed or never linked is not re-armed, so a bad state cannot loop.
$log = 'C:\peach-stage1\autoarm.log'
function L($m) { "{0:yyyy-MM-dd HH:mm:ss} $m" -f (Get-Date) | Add-Content $log }
if (!(Test-Path C:\peach-stage1\autoarm.enabled)) { L 'disabled'; exit }
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
# monotonic: the boot-time clock sync jumps Get-Date by hours (phone RTC is UTC)
$sw = [Diagnostics.Stopwatch]::StartNew(); $up = $false
while ($sw.Elapsed.TotalMinutes -lt 4) {
  $a = Get-NetAdapter -Name 'NX Wi-Fi' -ErrorAction SilentlyContinue
  if ($a -and $a.Status -eq 'Up') { $up = $true; break }
  Start-Sleep 10
}
$phase = (Get-ItemProperty $k -ErrorAction SilentlyContinue).ConnectPhase
if (!$up) { L "link not up this boot (phase=$phase), not re-arming"; exit }
if ((Get-FileHash C:\peach-stage1\fw\amss20.bin).Hash -ne '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85') { L 'firmware mismatch'; exit }
Set-ItemProperty $k ImsiMode 10 -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
& C:\peach-stage1\v2m_boot.ps1 -NoReboot | Out-Null
# ADSP (battery/charging) rides on the same rule: re-arm only after a healthy boot
$adsp = 'no'
if (Test-Path C:\peach-stage1\adsp.enabled) {
  mountvol S: /s | Out-Null
  Set-Content -LiteralPath S:\EFI\nx\adsp-once -Value 1 -Encoding ascii
  mountvol S: /d | Out-Null
  $adsp = 'yes'
}
L "link up (phase=$phase), armed next boot (adsp $adsp)"
