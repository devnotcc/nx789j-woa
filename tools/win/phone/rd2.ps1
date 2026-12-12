Get-Date
Get-ChildItem C:\Windows\Minidump | Select Name,LastWriteTime,Length | Format-Table -AutoSize
Get-WinEvent -FilterHashtable @{LogName='System';StartTime=(Get-Date).AddHours(-8)} -MaxEvents 400 -ErrorAction SilentlyContinue | ? { $_.Id -in 41,6008,1001,6005,6006,1074,12,13 } | % { '{0} {1}' -f $_.TimeCreated,$_.Id }
(Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters').PSObject.Properties | ? { $_.Name -match 'DriverVersion|RunStamp|Stamp|Time' } | % { '{0}={1}' -f $_.Name,$_.Value }
