# stress.ps1 [-Minutes 10] : load every core, log nxbatt readings every 30 s to C:\peach-stage1\stress.txt
param([int]$Minutes = 10)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
$log = 'C:\peach-stage1\stress.txt'
function S32($v) { if ($v -gt 2147483647) { $v - 4294967296 } else { $v } }
function Sample($tag) {
  $r = Get-ItemProperty $k
  $w = Get-CimInstance Win32_Battery
  $line = '{0:HH:mm:ss} {1} pct={2:N2} win={3} V={4:N3} I={5} P_mW={6} T={7:N1}C rt={8}' -f (Get-Date), $tag, ($r.BattCapacity / 100), $w.EstimatedChargeRemaining, ($r.BattVoltNow / 1e6), ((S32 $r.BattCurrNow) / 1000), ((S32 $r.BattPowerNow) / 1000), ($r.BattTemp / 100), $w.EstimatedRunTime
  $line | Add-Content $log; $line
}
Remove-Item $log -ErrorAction SilentlyContinue
Sample 'idle'
$n = [Environment]::ProcessorCount
$procs = 1..$n | ForEach-Object { Start-Process powershell -ArgumentList '-NoProfile', '-Command', 'while ($true) { $x = [math]::Sqrt(12345.678) * 1.0001 }' -WindowStyle Hidden -PassThru }
try {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while ($sw.Elapsed.TotalMinutes -lt $Minutes) { Start-Sleep 30; Sample 'load' | Out-Null }
} finally {
  $procs | ForEach-Object { Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
}
Sample 'end'
'DONE' | Add-Content $log
