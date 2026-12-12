$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
function S32($v) { if ($v -gt 2147483647) { $v - 4294967296 } else { $v } }
$sw = [Diagnostics.Stopwatch]::StartNew()
while ($sw.Elapsed.TotalMinutes -lt 6) {
  $r = Get-ItemProperty $k
  '{0:HH:mm:ss} T={1:N1}C batt={2}mA usb={3:N2}V/{4}mA pct={5:N2} cpu={6:N0}%' -f (Get-Date), ($r.BattTemp/100), ((S32 $r.BattCurrNow)/1000), ($r.UsbVoltNow/1e6), ($r.UsbCurrNow/1000), ($r.BattCapacity/100), (Get-Counter '\Processor(_Total)\% Processor Time').CounterSamples[0].CookedValue
  Start-Sleep 35
}
