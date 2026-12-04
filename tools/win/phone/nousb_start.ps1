# nousb_start.ps1: run nousb.ps1 detached as SYSTEM + a safety task that re-enables USB adapters after 5 min
Remove-Item C:\peach-stage1\nousb.txt -ErrorAction SilentlyContinue
$p = New-ScheduledTaskPrincipal -UserId SYSTEM -LogonType ServiceAccount -RunLevel Highest
$s = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Minutes 8) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
$a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\nousb.ps1'
Register-ScheduledTask -TaskName 'nx-nousb' -Action $a -Principal $p -Settings $s -Force | Out-Null
$safe = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -Command `"Get-NetAdapter | Where-Object { `$_.InterfaceDescription -match 'Remote NDIS|RNDIS' } | Enable-NetAdapter -Confirm:`$false`""
Register-ScheduledTask -TaskName 'nx-nousb-safety' -Action $safe -Trigger (New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes(5)) -Principal $p -Settings $s -Force | Out-Null
Start-ScheduledTask -TaskName 'nx-nousb'
'started'
