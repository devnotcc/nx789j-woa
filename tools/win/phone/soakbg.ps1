# soakbg.ps1 [-Minutes 60]: run soak.ps1 detached (scheduled task as SYSTEM), output C:\peach-stage1\soakbg.txt
param([int]$Minutes = 60)
Get-Process powershell -ErrorAction SilentlyContinue | Where-Object { $_.Id -ne $PID } | Out-Null
$cmd = "& C:\peach-stage1\soak.ps1 -Minutes $Minutes *> C:\peach-stage1\soakbg.txt; & C:\peach-stage1\regfind.ps1 '^(ConnectPhase|ConnectDeauthReason|ConnectBeaconMiss|LinkRekeyOk|LinkRekeyFail|LinkReconnects|LinkLastLoss)$' *>> C:\peach-stage1\soakbg.txt; 'DONE' | Add-Content C:\peach-stage1\soakbg.txt"
$a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -ExecutionPolicy Bypass -Command `"$cmd`""
$s = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Minutes ($Minutes + 20)) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
Register-ScheduledTask -TaskName 'nx-soak' -Action $a -Principal (New-ScheduledTaskPrincipal -UserId SYSTEM -LogonType ServiceAccount -RunLevel Highest) -Settings $s -Force | Out-Null
Remove-Item C:\peach-stage1\soakbg.txt -ErrorAction SilentlyContinue
Start-ScheduledTask -TaskName 'nx-soak'; Start-Sleep 3; (Get-ScheduledTask -TaskName 'nx-soak').State
