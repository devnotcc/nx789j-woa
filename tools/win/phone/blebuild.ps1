$csc = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$fx = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319'
& $csc /nologo /target:exe /out:C:\peach-stage1\blescan.exe "/r:C:\Windows\System32\WinMetadata\Windows.Devices.winmd" "/r:C:\Windows\System32\WinMetadata\Windows.Foundation.winmd" "/r:$fx\System.Runtime.WindowsRuntime.dll" "/r:$fx\System.Runtime.dll" "/r:$fx\System.Runtime.InteropServices.WindowsRuntime.dll" C:\peach-stage1\blescan.cs
if (Test-Path C:\peach-stage1\blescan.exe) { C:\peach-stage1\blescan.exe 10 }
$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
"Writes=$($p.Writes) Evt=$($p.EvtDelivered) Acl=$($p.AclDelivered) Dropped=$($p.Dropped) Overruns=$($p.Overruns) Stray=$($p.Stray)"
