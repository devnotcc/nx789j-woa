param([string]$Name = 'Xiaomi 13')
$u = (Get-CimInstance Win32_ComputerSystem).UserName
"interactive user: " + ($u -ne $null)
$log = 'C:\peach-stage1\btpair.log'
Remove-Item $log -ErrorAction SilentlyContinue
$cmd = "cmd /c C:\peach-stage1\btpair.exe pair `"$Name`" 12 > $log 2>&1"
$a = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument ("/c C:\peach-stage1\btpair.exe pair `"$Name`" 12 > $log 2>&1")
$pr = New-ScheduledTaskPrincipal -UserId $u -LogonType Interactive -RunLevel Highest
Register-ScheduledTask -TaskName nxbtpair -Action $a -Principal $pr -Force | Out-Null
Start-ScheduledTask -TaskName nxbtpair
for ($i = 0; $i -lt 90; $i++) { Start-Sleep 1; if ((Get-ScheduledTask nxbtpair).State -ne 'Running') { break } }
Get-Content $log -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName nxbtpair -Confirm:$false
$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
"Writes=$($p.Writes) Evt=$($p.EvtDelivered) Acl=$($p.AclDelivered) Dropped=$($p.Dropped)"
