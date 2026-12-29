# audio_install.ps1: the phone's own speakers and microphone (nxaudio). Runs on the phone as administrator. Needs nxbatt 0.5.1 or newer (it carries the link to the ADSP).
#   -Pkg <folder>  the driver folder    -Loud <n>  loudest level in 1/8 dB below full (48 = -6 dB is the default and the most the driver accepts; higher = quieter)
# aw882xx_acf.bin (the amplifiers' settings) comes from YOUR phone (Android: /vendor/firmware/aw882xx_acf.bin). It is not in the release.
param([string]$Pkg = 'C:\nx\drivers\nxaudio', [int]$Loud = 0)
$ErrorActionPreference = 'Stop'
$to = 'C:\Windows\System32\drivers\aw882xx_acf.bin'
if (!(Test-Path $to)) {
  $f = 'C:\peach-stage1\audiofw\aw882xx_acf.bin'
  if (!(Test-Path $f)) { throw "$f is missing. Copy it from your phone's Android: /vendor/firmware/aw882xx_acf.bin" }
  Copy-Item $f $to
}
$dc = 'C:\peach-stage1\nxwlan\devcon.exe'
$have = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'root\nxaudio' }
& $dc $(if ($have) { 'update' } else { 'install' }) "$Pkg\nxaudio.inf" root\nxaudio
if ($Loud) { $k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxaudio\Parameters'; if (!(Test-Path $k)) { New-Item $k -Force | Out-Null }; Set-ItemProperty $k Loud $Loud -Type DWord }
Start-Sleep 3
Get-PnpDevice -PresentOnly | Where-Object { $_.HardwareID -contains 'root\nxaudio' -or $_.Class -eq 'AudioEndpoint' } | Format-Table Status, Class, FriendlyName -AutoSize
