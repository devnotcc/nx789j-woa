$csc = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$fx = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319'
$wm = 'C:\Windows\System32\WinMetadata'
& $csc /nologo /target:exe /out:C:\peach-stage1\btpair.exe "/r:$wm\Windows.Devices.winmd" "/r:$wm\Windows.Foundation.winmd" "/r:$fx\System.Runtime.WindowsRuntime.dll" "/r:$fx\System.Runtime.dll" "/r:$fx\System.Runtime.InteropServices.WindowsRuntime.dll" "/r:$fx\System.Threading.Tasks.dll" "/r:System.Core.dll" C:\peach-stage1\btpair.cs
if (Test-Path C:\peach-stage1\btpair.exe) { C:\peach-stage1\btpair.exe list 15 }
