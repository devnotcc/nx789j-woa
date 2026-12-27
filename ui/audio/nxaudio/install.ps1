# puts the sound driver on this phone (or updates it)
param([int]$Loud=0)
$p='HKLM:\SYSTEM\CurrentControlSet\Services\nxaudio\Parameters'
if (!(Test-Path $p)) { New-Item $p -Force | Out-Null }
if ($Loud) { Set-ItemProperty $p Loud $Loud -Type DWord }
cd C:\peach-stage1\nxaudio
$d='C:\peach-stage1\nxwlan\devcon.exe'
if (Get-PnpDevice -ea 0 | ? { $_.HardwareID -contains 'root\nxaudio' }) { & $d update nxaudio.inf root\nxaudio } else { & $d install nxaudio.inf root\nxaudio }
Start-Sleep 3
Get-PnpDevice -PresentOnly | ? { $_.HardwareID -contains 'root\nxaudio' -or $_.Class -eq 'AudioEndpoint' } | ft Status,Class,FriendlyName,Problem -auto
gc C:\Windows\Temp\nxaudio.log -ea 0 | select -last 25
