# provision_offline.ps1: stage the NX789J drivers + setup into an OFFLINE Windows image. The setup boot already charges
# (ADSP started by the boot app); SetupComplete runs firstboot.ps1, which installs everything (keys + battery right away)
# and reboots once; from then on touch, Wi-Fi, Bluetooth and USB-C roles work.
# Run ELEVATED on the PC. Called by build_win_vhdx.ps1 -Package ..., or standalone on any mounted image:
#   .\provision_offline.ps1 -Win W: -Esp S: -Package <unzipped nx789j-woa-drivers-*> [-WifiFw <dir>] [-BtFw <dir>]
# Nothing here touches the phone. The values below are the ones the development phone ran with at park time.
param(
  [Parameter(Mandatory)] [string]$Win,        # drive of the offline Windows partition, e.g. W:
  [Parameter(Mandatory)] [string]$Esp,        # drive of its ESP, e.g. S:
  [Parameter(Mandatory)] [string]$Package,    # release folder: drivers\ services\ boot\ cert\
  [string]$WifiFw = '',                       # folder with the Peach firmware set from YOUR modem_a (amss20.bin, m3.bin, ...)
  [string]$BtFw = '',                         # folder with brhbtfw20.tlv + brhbtnv20.* from YOUR bluetooth_a
  [string]$Repo = (Resolve-Path "$PSScriptRoot\..\..").Path
)
$ErrorActionPreference = 'Stop'
if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole('Administrators')) { throw 'run elevated' }
$Win = $Win.TrimEnd('\').TrimEnd(':') + ':'; $Esp = $Esp.TrimEnd('\').TrimEnd(':') + ':'
if (!(Test-Path "$Win\Windows\System32\config\SYSTEM")) { throw "$Win is not an offline Windows partition" }
foreach ($p in 'drivers', 'services', 'boot\UsbHost.efi', 'cert\NX789J-Test.cer') { if (!(Test-Path "$Package\$p")) { throw "package incomplete: $p" } }
$TestedAmss = '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85'
$haveWifi = $WifiFw -and (Test-Path "$WifiFw\amss20.bin")
$haveBt = $BtFw -and (Test-Path "$BtFw\brhbtfw20.tlv")
if ($WifiFw -and !$haveWifi) { throw "no amss20.bin in $WifiFw" }
if ($BtFw -and !$haveBt) { throw "no brhbtfw20.tlv in $BtFw" }
function Say($m) { Write-Host "[provision] $m" }

# ---------- 1. ESP: boot app + persistent ADSP flag (charging/PD from the very first boot, no Windows driver needed)
New-Item -ItemType Directory -Force "$Esp\EFI\nx" | Out-Null
Copy-Item "$Package\boot\UsbHost.efi" "$Esp\EFI\nx\UsbHost.efi" -Force
Set-Content -LiteralPath "$Esp\EFI\nx\adsp" -Value 1 -Encoding ascii
Remove-Item "$Esp\EFI\nx\peach-msi-once", "$Esp\EFI\nx\peach-imsi-once" -ErrorAction SilentlyContinue   # never armed
Say "ESP: \EFI\nx\UsbHost.efi + adsp flag (Wi-Fi is armed later by firstboot.ps1, not on the setup boot)"

# ---------- 2. staging folder C:\peach-stage1 (all phone scripts expect it)
$St = "$Win\peach-stage1"
New-Item -ItemType Directory -Force $St, "$St\pkg", "$St\setup", "$St\nxlink" | Out-Null
Copy-Item "$Package\drivers\*" "$St\pkg\" -Recurse -Force
Copy-Item "$Package\boot\UsbHost.efi" "$St\UsbHostPeachV2m.efi" -Force       # v2m_boot.ps1 (called by autoarm) copies this to the ESP
Copy-Item "$Package\services\nxwdt.sys" "$St\nxwdt.sys" -Force
$scripts = @{ 'ui\wifi\phone\autoarm.ps1' = 'autoarm.ps1'; 'ui\wifi\phone\wifikeep.ps1' = 'wifikeep.ps1'; 'ui\wifi\phone\peachparams.ps1' = 'peachparams.ps1'
              'ui\wifi\phone\wlanprofile.ps1' = 'wlanprofile.ps1'; 'tools\win\v2m_boot.ps1' = 'v2m_boot.ps1'; 'tools\win\phone\acpiov.ps1' = 'acpiov.ps1'
              'tools\win\phone\usbfncfg.ps1' = 'usbfncfg.ps1'; 'ui\usbc\usbnosleep.ps1' = 'usbnosleep.ps1'; 'tools\win\phone\firstboot.ps1' = 'setup\firstboot.ps1'
              'tools\nxlink\phone\nxlink.cs' = 'nxlink\nxlink.cs'; 'tools\nxlink\phone\install.ps1' = 'nxlink\install.ps1' }
foreach ($s in $scripts.Keys) { Copy-Item "$Repo\$s" "$St\$($scripts[$s])" -Force }
$aml = "$Package\boot\dsdt_nx789j.aml"; if (!(Test-Path $aml)) { $aml = "$Repo\install\acpi\dsdt_nx789j.aml" }
Copy-Item $aml "$St\setup\dsdt_nx789j.aml" -Force
if ($haveWifi) {
  New-Item -ItemType Directory -Force "$St\fw" | Out-Null; Copy-Item "$WifiFw\*" "$St\fw\" -Recurse -Force
  $h = (Get-FileHash "$WifiFw\amss20.bin").Hash
  if ($h -ne $TestedAmss) {
    Write-Warning "amss20.bin differs from the tested firmware ($h). Patching the hash check in autoarm/peachparams; Wi-Fi may not work."
    foreach ($f in 'autoarm.ps1', 'peachparams.ps1') { (Get-Content "$St\$f" -Raw).Replace($TestedAmss, $h) | Set-Content "$St\$f" -NoNewline -Encoding ascii }
  }
  foreach ($f in 'regdb.bin', 'bdwlan.elf', 'tmel_peach_20.elf', 'aux_ucode20.elf', 'phy_ucode20.elf', 'qdss_trace_config_v2.cfg') { if (!(Test-Path "$WifiFw\$f")) { Write-Warning "Wi-Fi firmware set has no $f" } }
}
if ($haveBt) { New-Item -ItemType Directory -Force "$St\bt" | Out-Null; Copy-Item "$BtFw\*" "$St\bt\" -Recurse -Force }
$opt = @{ Wifi = [bool]$haveWifi; Bt = [bool]$haveBt }
$opt | ConvertTo-Json | Set-Content "$St\setup\options.json" -Encoding ascii
Say "staged C:\peach-stage1 (wifi fw: $haveWifi, bt fw: $haveBt)"

# ---------- 3. kernel service binaries + test certificate (all registry work happens live in firstboot.ps1: offline
# DISM and RegLoadKey cannot open the 26300 image's hives from a 26100 x64 host, and no driver installs before it anyway)
foreach ($s in 'nxclk', 'nxtemp', 'nxwdt', 'nxufs') { Copy-Item "$Package\services\$s.sys" "$Win\Windows\System32\drivers\$s.sys" -Force }
Copy-Item "$Package\cert\NX789J-Test.cer" "$St\setup\NX789J-Test.cer" -Force

# ---------- 4. SetupComplete -> firstboot.ps1 (root devices, tasks, USB link, ACPI override, Wi-Fi arm, one reboot)
New-Item -ItemType Directory -Force "$Win\Windows\Setup\Scripts" | Out-Null
@'
@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\setup\firstboot.ps1 > C:\peach-stage1\setup\firstboot.out 2>&1
'@ | Set-Content "$Win\Windows\Setup\Scripts\SetupComplete.cmd" -Encoding ascii
Say "SetupComplete.cmd -> C:\peach-stage1\setup\firstboot.ps1"
Say 'done'
