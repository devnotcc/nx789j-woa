$a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\autoarm.ps1'
$t = New-ScheduledTaskTrigger -AtStartup
$p = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
$s = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Minutes 10) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
Register-ScheduledTask -TaskName 'nx-wifi-autoarm' -Action $a -Trigger $t -Principal $p -Settings $s -Force | Out-Null
Set-Content C:\peach-stage1\autoarm.enabled 1
(Get-ScheduledTask -TaskName 'nx-wifi-autoarm').State
& C:\peach-stage1\autoarm.ps1
Get-Content C:\peach-stage1\autoarm.log -Tail 2
(Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters).BhiArm
