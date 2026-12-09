# wlanguard.ps1 (boot task, SYSTEM): only acts when C:\peach-stage1\wlan11.test exists (one-shot WiFiCx trial boot).
# Waits up to 6 min for internet over any non-Tailscale adapter, then ALWAYS re-arms the normal mode-10 boot
# (ImsiMode 10 + BhiArm + ESP pcie-once/peach-v2m-once + adsp-once). If the network never came up it reboots,
# so a failed trial cannot strand the phone without SSH.
$log = 'C:\peach-stage1\wlanguard.log'
function L($m) { "{0:yyyy-MM-dd HH:mm:ss} $m" -f (Get-Date) | Add-Content $log }
$flag = 'C:\peach-stage1\wlan11.test'
if (!(Test-Path $flag)) { exit }
Remove-Item $flag -Force
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
$sw = [Diagnostics.Stopwatch]::StartNew(); $ok = $false
while ($sw.Elapsed.TotalMinutes -lt 6) {
  $r = Get-NetRoute -DestinationPrefix 0.0.0.0/0 -ErrorAction SilentlyContinue | Where-Object { $_.InterfaceAlias -notlike 'Tailscale*' }
  if ($r -and (Test-Connection 1.1.1.1 -Count 1 -Quiet)) { $ok = $true; break }
  Start-Sleep 10
}
$mode = (Get-ItemProperty $k -ErrorAction SilentlyContinue).EffectiveImsiMode
$alias = ($r | Select-Object -First 1).InterfaceAlias
& C:\peach-stage1\peachparams.ps1 -Mode 10 | Out-Null
L ("trial boot: effective mode {0}, net {1} via '{2}' after {3:N0}s; re-armed mode 10" -f $mode, $ok, $alias, $sw.Elapsed.TotalSeconds)
if (!$ok) { L 'no network -> reboot'; shutdown /r /t 10 }
