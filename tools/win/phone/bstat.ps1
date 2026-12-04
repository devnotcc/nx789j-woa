$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
$r = Get-ItemProperty $p
"phase: $($r.Phase)  rounds: $($r.Rounds)  req/rep: $($r.Requests)/$($r.Replies)"
"capacity: $($r.BattCapacity/100)%  status: $($r.BattStatus)  usb: $($r.UsbOnline) $($r.UsbVoltNow/1e6)V $($r.UsbCurrNow/1e6)A"
Get-CimInstance Win32_Battery | Select-Object Name, EstimatedChargeRemaining, BatteryStatus, EstimatedRunTime | Format-List | Out-String
Get-CimInstance -Namespace root\wmi BatteryStatus -ErrorAction SilentlyContinue | Select-Object PowerOnline, Charging, Discharging, RemainingCapacity, ChargeRate, DischargeRate, Voltage | Format-List | Out-String
Get-CimInstance -Namespace root\wmi BatteryFullChargedCapacity -ErrorAction SilentlyContinue | Select-Object FullChargedCapacity | Format-List | Out-String
