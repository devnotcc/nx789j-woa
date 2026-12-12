$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
foreach ($n in 'BaudRfr','BaudPreMs','BaudVia') { Remove-ItemProperty $k -Name $n -ErrorAction SilentlyContinue }
'ok'
