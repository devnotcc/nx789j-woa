# radio_install.ps1: installs or updates the Wi-Fi and Bluetooth drivers (nxpeach, nxwifi, nxbt, nxhfp). Runs on the phone as administrator.
#   -Pkg <folder>  the "drivers" folder of the release    -Repo <folder>  this repository on the phone    -NoWifi / -NoBt  leave that part out
# Wi-Fi drops while it runs, so start it on the phone itself or as a scheduled task, not over ssh. A restart at the end is needed.
# The firmware comes from YOUR phone and is not in the release: C:\peach-stage1\fw (Wi-Fi) and C:\peach-stage1\bt (Bluetooth).
param([string]$Pkg = 'C:\nx\drivers', [string]$Repo = 'C:\nx', [switch]$NoWifi, [switch]$NoBt)
$ErrorActionPreference = 'Stop'
if (!([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Start PowerShell as administrator' }
$st = 'C:\peach-stage1'; $dc = "$st\nxwlan\devcon.exe"; $svc = 'HKLM:\SYSTEM\CurrentControlSet\Services'
if (!(Test-Path $dc)) { throw "$dc is missing (devcon from the WDK, see POST-INSTALL step 0)" }
if (!$NoWifi -and !(Test-Path "$st\fw\amss20.bin")) { "No Wi-Fi firmware in $st\fw: Wi-Fi is left out"; $NoWifi = $true }
if (!$NoBt -and !(Test-Path "$st\bt\brhbtfw20.tlv")) { "No Bluetooth firmware in $st\bt: Bluetooth is left out"; $NoBt = $true }
$need = @(); if (!$NoWifi) { $need += 'nxpeach', 'nxwifi' }; if (!$NoBt) { $need += 'nxbt', 'nxhfp' }
foreach ($d in $need) { if (!(Test-Path "$Pkg\$d\$d.inf")) { throw "$Pkg\$d\$d.inf is missing" } }

function Set-Dword($name, $vals) { $k = "$svc\$name\Parameters"; if (!(Test-Path $k)) { New-Item $k -Force | Out-Null }; foreach ($n in $vals.Keys) { Set-ItemProperty $k $n ([int]$vals[$n]) -Type DWord } }
function Install-Root($d) {
  $have = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains "root\$d" }
  $what = if ($have) { 'update' } else { 'install' }
  & $dc $what "$Pkg\$d\$d.inf" "root\$d" | Out-Null
  "$d $what -> $LASTEXITCODE (0 = done, 1 = done after a restart)"
}
if (!$NoBt) {
  Set-Dword nxbt @{ Mode = 3; StartDelayMs = 3000; Baud = 17 }   # 3 = Bluetooth on, 17 = 3.2 Mbaud
  Install-Root nxbt; Install-Root nxhfp
}
if (!$NoWifi) {
  if (Get-ScheduledTask nx-wifi-keep -ErrorAction SilentlyContinue) { Stop-ScheduledTask nx-wifi-keep }   # runs again after the restart
  $k = "$svc\nxpeach\Parameters"
  $fresh = !(Get-ItemProperty $k -ErrorAction SilentlyContinue).BhiFirmwarePath
  $net = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'root\nxwifi' }
  # The chip is running and can only be started once per start of the phone: pause the adapter and keep the new driver from starting the chip again.
  if ($net) { $net | Disable-PnpDevice -Confirm:$false -ErrorAction SilentlyContinue }
  if (!$fresh) { Set-Dword nxpeach @{ BhiArm = 0 } }
  try {
    pnputil /add-driver "$Pkg\nxpeach\nxpeach.inf" /install | Out-Null; "nxpeach -> $LASTEXITCODE (0 = done, 3010 = done after a restart, 259 = already there)"
    Install-Root nxwifi
  } finally {
    if (!$fresh) { Set-Dword nxpeach @{ BhiArm = 1; WlanArm = 2; StartTries = 0 } }
    if ($net) { $net | Enable-PnpDevice -Confirm:$false -ErrorAction SilentlyContinue }
  }
  Set-Dword nxwifi @{ Arm = 2 }
  if (Test-Path "$Repo\ui\wifi\phone\wifikeep.ps1") { Copy-Item "$Repo\ui\wifi\phone\wifikeep.ps1" "$st\wifikeep.ps1" -Force }
  if ($fresh) { 'First installation: now run C:\nx\ui\wifi\phone\peachparams.ps1 -Mode 11 -WlanArm 2 and set up the boot tasks (POST-INSTALL step 5), then restart.' }
}
'Restart the phone now.'
