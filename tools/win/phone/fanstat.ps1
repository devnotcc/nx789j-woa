function S32($v) { if ($v -gt 2147483647) { $v - 4294967296 } else { $v } }
for ($i=0; $i -lt 4; $i++) {
$t = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxtemp'; $r = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
"soc $($t.MaxC10/10)C batt $($t.BattC10/10)C fan $($t.FanOn) tach $($t.TachHz)Hz | chg $((S32 $r.BattCurrNow)/1000)mA usb $($r.UsbVoltNow/1e6)V $($r.UsbCurrNow/1000)mA pct $($r.BattCapacity/100)"
Start-Sleep 20 }
