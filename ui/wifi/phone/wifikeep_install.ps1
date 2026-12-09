# Registers nx-wifi-keep (SYSTEM, at startup) running C:\peach-stage1\wifikeep.ps1. Remove: Unregister-ScheduledTask nx-wifi-keep
Copy-Item (Join-Path $PSScriptRoot 'wifikeep.ps1') C:\peach-stage1\wifikeep.ps1 -Force
$a = New-ScheduledTaskAction -Execute powershell.exe -Argument '-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File C:\peach-stage1\wifikeep.ps1'
$t = New-ScheduledTaskTrigger -AtStartup
$s = New-ScheduledTaskSettingsSet -ExecutionTimeLimit ([TimeSpan]::Zero) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1)
Register-ScheduledTask -TaskName nx-wifi-keep -Action $a -Trigger $t -Settings $s -User SYSTEM -RunLevel Highest -Force | Out-Null
Start-ScheduledTask nx-wifi-keep
(Get-ScheduledTask nx-wifi-keep).State
