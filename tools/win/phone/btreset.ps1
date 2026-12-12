$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
foreach ($n in 'BaudRfr','BaudPreMs','BaudVerify','SegGapUs') { Remove-ItemProperty $k -Name $n -ErrorAction SilentlyContinue }
Set-ItemProperty $k -Name PinDrive -Value 3 -Type DWord
Set-ItemProperty $k -Name Baud -Value 0 -Type DWord
'reset ok'
