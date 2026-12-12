param([int]$Secs = 60)
$csc = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$fx = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319'
$wm = 'C:\Windows\System32\WinMetadata'
if (!(Test-Path C:\peach-stage1\a2dp.exe) -or (Get-Item C:\peach-stage1\a2dp.cs).LastWriteTime -gt (Get-Item C:\peach-stage1\a2dp.exe).LastWriteTime) {
  & $csc /nologo /target:exe /out:C:\peach-stage1\a2dp.exe "/r:$wm\Windows.Devices.winmd" "/r:$wm\Windows.Foundation.winmd" "/r:$wm\Windows.Media.winmd" "/r:$fx\System.Runtime.WindowsRuntime.dll" "/r:$fx\System.Runtime.dll" "/r:$fx\System.Runtime.InteropServices.WindowsRuntime.dll" C:\peach-stage1\a2dp.cs
}
if (!(Test-Path C:\peach-stage1\a2dp.exe)) { 'build failed'; exit 1 }
$u = (Get-CimInstance Win32_ComputerSystem).UserName
$log = 'C:\peach-stage1\a2dp.log'
Remove-Item $log -ErrorAction SilentlyContinue
$act = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument ("/c C:\peach-stage1\a2dp.exe $Secs > $log 2>&1")
$pr = New-ScheduledTaskPrincipal -UserId $u -LogonType Interactive -RunLevel Highest
Register-ScheduledTask -TaskName nxa2dp -Action $act -Principal $pr -Force | Out-Null
Start-ScheduledTask -TaskName nxa2dp
"task started"
