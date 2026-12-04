$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
$r = Get-ItemProperty $p
"phase: $($r.Phase)  rounds: $($r.Rounds)  req/rep: $($r.Requests)/$($r.Replies)"
"capacity: $($r.BattCapacity/100)%  status: $($r.BattStatus)  usb: $($r.UsbOnline) $($r.UsbVoltNow/1e6)V $($r.UsbCurrNow/1e6)A"
Get-CimInstance Win32_Battery | Select-Object Name, EstimatedChargeRemaining, BatteryStatus, EstimatedRunTime | Format-List | Out-String
Get-CimInstance -Namespace root\wmi BatteryStatus -ErrorAction SilentlyContinue | Select-Object PowerOnline, Charging, Discharging, RemainingCapacity, ChargeRate, DischargeRate, Voltage | Format-List | Out-String
Get-CimInstance -Namespace root\wmi BatteryFullChargedCapacity -ErrorAction SilentlyContinue | Select-Object FullChargedCapacity | Format-List | Out-String
$r = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
function S32($v) { if ($v -gt 2147483647) { $v - 4294967296 } else { $v } }
"raw: volt $($r.BattVoltNow) curr $(S32 $r.BattCurrNow) power $(S32 $r.BattPowerNow) rounds $($r.Rounds) usbonline $($r.UsbOnline)"
