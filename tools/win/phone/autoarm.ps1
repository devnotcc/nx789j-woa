# autoarm.ps1 (boot task, SYSTEM): if C:\peach-stage1\autoarm.enabled exists and THIS boot's Wi-Fi link came up
# ("Wi-Fi" = WiFiCx nxwifi, or legacy "NX Wi-Fi", Up within 4 min), arm mode 11 (PeachWlan, WlanArm=2) for the next
# boot (BhiArm=1 + ESP pcie-once/peach-v2m-once, no reboot). C:\peach-stage1\mode10.force keeps the old nxwlan mode 10.
# A boot that reached this task (Windows healthy 4 min) but never linked is still re-armed, at most 3 boots in a row
# (C:\peach-stage1\autoarm.fails); after that it stops, so a bad state cannot loop forever.
# ADSP (battery/charging/PD/USB-C) does NOT depend on Wi-Fi (2026-12-06): UEFI loads it every boot from the persistent
# ESP flag \EFI\nx\adsp. This task re-asserts that flag (+ adsp-once) FIRST, before the Wi-Fi wait.
# Undo: delete S:\EFI\nx\adsp (mountvol S: /s), or from Android mount the ESP (sda13, vfat) and delete EFI/nx/adsp.
$log = 'C:\peach-stage1\autoarm.log'
function L($m) { "{0:yyyy-MM-dd HH:mm:ss} $m" -f (Get-Date) | Add-Content $log }
if (!(Test-Path C:\peach-stage1\autoarm.enabled)) { L 'disabled'; exit }
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
$adsp = 'no'
if (Test-Path C:\peach-stage1\adsp.enabled) {
  mountvol S: /s | Out-Null
  if (!(Test-Path S:\EFI\nx\adsp)) { Set-Content -LiteralPath S:\EFI\nx\adsp -Value 1 -Encoding ascii }
  Set-Content -LiteralPath S:\EFI\nx\adsp-once -Value 1 -Encoding ascii
  mountvol S: /d | Out-Null
  $adsp = 'yes'
}
# Was the Wi-Fi chip switched on for this start at all? The boot app does that only when it finds pcie-once, and every start uses
# that file up, also one that never reached Windows (battery empty, crash, power button). Then nothing was tried in this start, so
# there is nothing to wait for: write the files again now and restart by itself, once; autoarm.again stays until a link came up.
$again = 'C:\peach-stage1\autoarm.again'
function Chip { [bool](Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object InstanceId -like 'PCI\VEN_17CB&DEV_110E*') }
$c = Chip
for ($i = 0; $i -lt 5 -and !$c; $i++) { Start-Sleep 2; $c = Chip }
if (!$c -and !(Test-Path C:\peach-stage1\mode10.force)) {
  Set-ItemProperty $k ImsiMode 11 -Type DWord
  Set-ItemProperty $k WlanArm 2 -Type DWord
  Set-ItemProperty $k BhiArm 1 -Type DWord
  & C:\peach-stage1\v2m_boot.ps1 -NoReboot | Out-Null
  if (Test-Path $again) { L "the Wi-Fi chip is off again after a restart; armed for the next start, no restart by itself (adsp $adsp)"; exit }
  Set-Content $again 1
  L "the Wi-Fi chip is off in this start (its files were used up); armed again, restarting once (adsp $adsp)"
  Write-VolumeCache C
  shutdown /r /t 5 /c "Wi-Fi was not started. The phone restarts once to switch it on."
  exit
}
# monotonic: the boot-time clock sync jumps Get-Date by hours (phone RTC is UTC)
$sw = [Diagnostics.Stopwatch]::StartNew(); $up = $false; $cable = $false
while ($sw.Elapsed.TotalMinutes -lt 4) {
  $a = Get-NetAdapter -Name 'Wi-Fi','NX Wi-Fi' -ErrorAction SilentlyContinue | Where-Object Status -eq 'Up'
  if ($a) { $up = $true; break }
  # With a network cable (USB hub) Windows leaves Wi-Fi disconnected on purpose: that is no failed boot
  $cable = $sw.Elapsed.TotalSeconds -gt 60 -and
    [bool](Get-NetAdapter -Name 'Wi-Fi' -ErrorAction SilentlyContinue | Where-Object Status -eq 'Disconnected') -and
    [bool](Get-NetAdapter -Physical -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq 'Up' -and $_.PhysicalMediaType -eq '802.3' -and $_.Name -notlike '*Wi-Fi*' })
  if ($cable) { break }
  Start-Sleep 10
}
$phase = (Get-ItemProperty $k -ErrorAction SilentlyContinue).ConnectPhase
$ff = 'C:\peach-stage1\autoarm.fails'
$fails = 0; if (Test-Path $ff) { $fails = [int](Get-Content $ff) }
if ($cable) { Set-Content $ff 0 } elseif ($up) { Set-Content $ff 0; if (Test-Path $again) { Remove-Item -LiteralPath $again } } else {
  if ($fails -ge 3) { L "link not up this boot (phase=$phase), $fails failed boots in a row, not re-arming Wi-Fi (adsp $adsp)"; exit }
  $fails++; Set-Content $ff $fails
  L "link not up this boot (phase=$phase), re-arming anyway (failed boot $fails of 3)"
}
if ((Get-FileHash C:\peach-stage1\fw\amss20.bin).Hash -ne '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85') { L "firmware mismatch (adsp $adsp)"; exit }
$mode = if (Test-Path C:\peach-stage1\mode10.force) { 10 } else { 11 }
Set-ItemProperty $k ImsiMode $mode -Type DWord
Set-ItemProperty $k WlanArm 2 -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
& C:\peach-stage1\v2m_boot.ps1 -NoReboot | Out-Null
if ($up) { L "link up via $($a[0].Name), armed mode $mode next boot (adsp $adsp)" } elseif ($cable) { L "network cable in use, Wi-Fi idle; armed mode $mode next boot (adsp $adsp)" } else { L "armed mode $mode next boot after a failed link (adsp $adsp)" }
