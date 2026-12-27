# Runs on the phone over SSH: starts vk.ps1 on the visible desktop and prints what it said. usage: desk.ps1 <exe> <arguments> <max seconds> [TU_DEBUG]
param([string]$Exe, [string]$A, [int]$Max = 30, [string]$TuDebug = '', [string]$Level = 'Highest')
$o = 'C:\peach-stage1\turnip\desk.txt'; Remove-Item $o -EA 0
$c = "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command `"& C:\peach-stage1\turnip\vk.ps1 -Exe '$Exe' -A '$A' -Max $Max -TuDebug '$TuDebug' *> $o; 'DONE' >> $o`""
$t = New-ScheduledTaskAction -Execute powershell.exe -Argument $c
$pr = New-ScheduledTaskPrincipal -UserId "$env:COMPUTERNAME\nx" -LogonType Interactive -RunLevel $Level
$se = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
Register-ScheduledTask -TaskName nxgpu-desk -Action $t -Principal $pr -Settings $se -Force | Out-Null
Start-ScheduledTask nxgpu-desk
$e = (Get-Date).AddSeconds($Max + 12)
while ((Get-Date) -lt $e -and -not ((Test-Path $o) -and (gc $o -Tail 1) -eq 'DONE')) { Start-Sleep -Milliseconds 300 }
gc $o; Unregister-ScheduledTask nxgpu-desk -Confirm:$false
