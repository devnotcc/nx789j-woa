# Run once from an ADMIN PowerShell. Makes nxlinkpc start elevated at logon (needed for the USB port cycle that
# recovers a dropped phone link), replacing the non-elevated Startup-folder shortcut.
$exe = 'C:\zte\woa-redmagic\tools\nxlink\pc\nxlinkpc.exe'
$user = "$env:USERDOMAIN\$env:USERNAME"
$a = New-ScheduledTaskAction -Execute $exe
$t = New-ScheduledTaskTrigger -AtLogOn -User $user
$p = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
$s = New-ScheduledTaskSettingsSet -ExecutionTimeLimit ([TimeSpan]::Zero) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName 'nxlinkpc' -Action $a -Trigger $t -Principal $p -Settings $s -Force | Out-Null

# the old shortcut would start a non-elevated copy first and win the single-instance mutex
$lnk = Join-Path ([Environment]::GetFolderPath('Startup')) 'nxlinkpc.lnk'
if (Test-Path $lnk) { Rename-Item $lnk 'nxlinkpc.lnk.disabled' -Force }

Stop-Process -Name nxlinkpc -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1
Start-ScheduledTask -TaskName 'nxlinkpc'
Start-Sleep -Seconds 2
Get-ScheduledTask -TaskName 'nxlinkpc' | Select-Object TaskName, State
'nxlinkpc elevated: ' + [bool](Get-Process nxlinkpc -ErrorAction SilentlyContinue)
