(Get-CimInstance Win32_OperatingSystem).LastBootUpTime
$p=Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
$p.PSObject.Properties | ? { $_.Name -match '^(Rst|BhiSecond|QmiRestart|QmiCal|QmiColdBoot|QmiPhase|QmiNtStatus|QmiHostCal|BhiArm|QmiEffectiveRestart|QmiEffectiveColdBoot)' } | % { '{0}={1}' -f $_.Name, $_.Value }
Get-WinEvent -FilterHashtable @{LogName='System';Id=41,6008,1001} -MaxEvents 4 -ErrorAction SilentlyContinue | % { $m=($_.Message -replace '\s+',' '); '{0} {1} {2}' -f $_.TimeCreated,$_.Id,$m.Substring(0,[Math]::Min(220,$m.Length)) }
