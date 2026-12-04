Remove-Item C:\peach-stage1\standby.txt -ErrorAction SilentlyContinue
$p = New-ScheduledTaskPrincipal -UserId SYSTEM -LogonType ServiceAccount -RunLevel Highest
$s = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Minutes 10) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -WakeToRun
$a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\standby.ps1'
Register-ScheduledTask -TaskName 'nx-standby' -Action $a -Principal $p -Settings $s -Force | Out-Null
$r = New-ScheduledTaskAction -Execute 'powercfg.exe' -Argument '/change standby-timeout-ac 0'
Register-ScheduledTask -TaskName 'nx-standby-safety' -Action $r -Trigger (New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes(9)) -Principal $p -Settings $s -Force | Out-Null
Start-ScheduledTask -TaskName 'nx-standby'
'started'
