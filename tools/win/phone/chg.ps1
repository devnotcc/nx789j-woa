$r = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
function S32($v) { if ($v -gt 2147483647) { $v - 4294967296 } else { $v } }
"rounds $($r.Rounds) status $($r.BattStatus) health $($r.BattHealth) chgtype $($r.BattChgType) pct $($r.BattCapacity/100) T $($r.BattTemp/100)C"
"batt V $($r.BattVoltNow/1e6) I $((S32 $r.BattCurrNow)/1000) mA  chglim $($r.BattChgLim) / $($r.BattChgLimMax)"
"usb online $($r.UsbOnline) V $($r.UsbVoltNow/1e6) I $($r.UsbCurrNow/1000) mA max $($r.UsbCurrMax/1000) limit $($r.UsbInputLimit/1000) type $($r.UsbType) adap $($r.UsbAdapType)"
"uptime(min) " + [int]((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).TotalMinutes
