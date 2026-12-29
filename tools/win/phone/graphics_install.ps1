# graphics_install.ps1: GPU driver (nxgpu), display driver (nxdisp), Vulkan for all programs. Runs on the phone as administrator.
#   -Pkg <folder>  the 'graphics' folder of the release    -FullSpeed  allow 1200 MHz (10S Pro; see the note)    -Remove  undo
# The four GPU firmware files come from YOUR phone (Android: /vendor/firmware/gen80000_*). They are not in the release.
param([string]$Pkg = 'C:\nx\graphics', [switch]$FullSpeed, [switch]$Remove)
$ErrorActionPreference = 'Stop'
$svc = 'HKLM:\SYSTEM\CurrentControlSet\Services'; $drv = 'C:\Windows\System32\drivers'; $fw = 'C:\peach-stage1\gpufw'
if ($Remove) {
  if (Test-Path "$svc\nxdisp\Parameters") { Set-ItemProperty "$svc\nxdisp\Parameters" Mode 0 -Type DWord }
  Remove-Item C:\Windows\System32\ACPITABL.dat -ErrorAction SilentlyContinue
  & "$Pkg\vulkan\install.ps1" -Remove
  'removed: Windows uses its basic display driver from the next start'; return
}
if (!(Get-Service nxwdt -ErrorAction SilentlyContinue)) { throw 'Install nxwdt first (POST-INSTALL step 1): without it a hang needs a forced restart.' }
if (!(Get-Service nxtemp -ErrorAction SilentlyContinue)) { throw 'Install nxtemp first (POST-INSTALL step 7): without it nothing slows the GPU down when the battery is hot.' }
foreach ($f in @(@('gen80000_gmu.bin', 88896), @('gen80000_sqe.fw', 0), @('gen80000_aqe.fw', 0), @('gen80000_zap.mbn', 0))) {
  $p = "$fw\$($f[0])"; if (!(Test-Path $p)) { throw "$p is missing. Copy it from your phone's Android: /vendor/firmware/$($f[0])" }
  if ($f[1] -and (Get-Item $p).Length -ne $f[1]) { throw "$p has a size this driver does not know (other stock version). Stop here and open an issue." }
}
# Windows must not move interrupts between cores: the hypervisor loses them or crashes over it
& "$Pkg\lockirq.ps1"
# Storage link: must be set up before games may heat the phone
& "$PSScriptRoot\nxufs_install.ps1" -From $Pkg
# GPU driver. It checks the firmware files itself and refuses unknown ones.
if ((Get-Service nxgpu -ErrorAction SilentlyContinue).Status -eq 'Running') { Move-Item "$drv\nxgpu.sys" "$drv\nxgpu.$(Get-Date -Format HHmmss).old" }
Copy-Item "$Pkg\nxgpu.sys" "$drv\nxgpu.sys" -Force
if (!(Get-Service nxgpu -ErrorAction SilentlyContinue)) { sc.exe create nxgpu type= kernel start= demand binPath= System32\drivers\nxgpu.sys | Out-Null }
# Not every chip is made for the same top speed. Step 11 = 900 MHz is in every NX789J's table; the 10S Pro goes to 1200 (step 15), the 10 Pro to 1100 (step 14).
Set-ItemProperty "$svc\nxgpu" MaxSpeed $(if ($FullSpeed) { 15 } else { 11 }) -Type DWord
& "$Pkg\vulkan\install.ps1"
# Display driver: a small extra ACPI table makes its device appear
Copy-Item "$Pkg\nxdisp\ACPITABL.dat" C:\Windows\System32\ACPITABL.dat -Force
pnputil /add-driver "$Pkg\nxdisp\nxdisp.inf" /install | Select-Object -Last 3
$k = "$svc\nxdisp\Parameters"; if (!(Test-Path $k)) { New-Item $k -Force | Out-Null }
foreach ($v in @(@('Mode', 2), @('Boot', 1), @('Tries', 0), @('Hz', 144), @('Wddm', 0x2400))) { Set-ItemProperty $k $v[0] $v[1] -Type DWord }
# Direct3D 8, 9 and 12 per game: a shortcut to drag a game's .exe onto
$g = 'C:\Program Files\nxgpu\games'; New-Item -ItemType Directory -Force $g | Out-Null; Copy-Item "$Pkg\games\*" $g -Recurse -Force
$l = (New-Object -ComObject WScript.Shell).CreateShortcut("$env:PUBLIC\Desktop\Direct3D for a game - drag its exe here.lnk")
$l.TargetPath = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"; $l.Arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$g\game.ps1`""
$l.IconLocation = "$env:SystemRoot\System32\dxdiag.exe,0"; $l.Save()
Write-VolumeCache C
'done. Restart the phone. If the picture does not come: two failed starts turn the driver off by itself (log: C:\Windows\Temp\nxdisp.log).'
