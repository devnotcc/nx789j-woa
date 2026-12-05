# idle power sample: battery + USB, 3 min, nothing else running
param([int]$Sec = 180)
function S32($v) { if ($v -gt 2147483647) { $v - 4294967296 } else { $v } }
$k='HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
$r0 = Get-ItemProperty $k; $sw=[Diagnostics.Stopwatch]::StartNew(); $n=0; $sb=0.0; $su=0.0; $last=-1
while ($sw.Elapsed.TotalSeconds -lt $Sec) { $r = Get-ItemProperty $k
  if ($r.Rounds -ne $last) { $last=$r.Rounds; $n++
    $sb += ($r.BattVoltNow/1e6) * (-(S32 $r.BattCurrNow)/1e6); $su += ($r.UsbVoltNow/1e6) * ($r.UsbCurrNow/1e6) }
  Start-Sleep 5 }
$c = Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 3
"samples $n  batt-out {0:N2} W  usb-in {1:N2} W  total {2:N2} W  cpu {3:N1}%  pct {4}" -f ($sb/$n), ($su/$n), (($sb+$su)/$n), (($c.CounterSamples.CookedValue | Measure -Average).Average), ($r.BattCapacity/100)
