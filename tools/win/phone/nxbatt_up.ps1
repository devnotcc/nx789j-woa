$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
Set-ItemProperty $p Arm 0 -Type DWord
cd C:\peach-stage1\nxbatt
C:\peach-stage1\nxwlan\devcon.exe update nxbatt.inf root\nxbatt
(Get-PnpDevice | Where-Object { $_.HardwareID -contains 'root\nxbatt' } | Get-PnpDeviceProperty DEVPKEY_Device_DriverVersion).Data
Set-ItemProperty $p Arm 1 -Type DWord
Get-Content C:\peach-stage1\autoarm.log -Tail 1
mountvol S: /s; Get-ChildItem S:\EFI\nx -Filter *once* | ForEach-Object Name; mountvol S: /d
