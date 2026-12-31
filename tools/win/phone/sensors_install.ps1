# sensors_install.ps1: motion sensor for Windows (auto-rotate). Runs on the phone as administrator. Needs nxbatt 0.6.14 or newer. Restart afterwards.
#   -From <file>   sensors.tar from YOUR phone's Android (POST-INSTALL step 11 shows how to make it). It is not in the release and must not be shared:
#                  it holds the maker's sensor settings and your phone's own calibration.
#   -Pkg <folder>  the driver folder    -Fresh  replace settings that are there already    -Remove  switch it off again
param([string]$From = 'C:\peach-stage1\sensors.tar', [string]$Pkg = 'C:\nx\drivers\nxsens', [switch]$Fresh, [switch]$Remove)
$ErrorActionPreference = 'Stop'
if (!([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Start PowerShell as administrator' }
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'; $to = 'C:\Windows\System32\nxsns'; $dc = 'C:\peach-stage1\nxwlan\devcon.exe'
if (!(Test-Path $dc)) { throw "$dc is missing (devcon from the WDK, see POST-INSTALL step 0)" }
$batt = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'root\nxbatt' } | Select-Object -First 1
if (!$batt) { throw 'nxbatt is not installed (POST-INSTALL step 4)' }
if ($Remove) {
  Set-ItemProperty $k Sens 0 -Type DWord; Set-ItemProperty $k SensFs 0 -Type DWord
  & $dc remove root\nxsens | Out-Null
  "sensor off from the next start. Your settings are still in $to"; return
}
$ver = [version](Get-PnpDeviceProperty -InstanceId $batt.InstanceId -KeyName DEVPKEY_Device_DriverVersion).Data
if ($ver -lt [version]'0.6.14.0') { throw "nxbatt $ver is too old: run power_install.ps1 first" }
if (!(Test-Path "$Pkg\nxsens.inf")) { throw "$Pkg\nxsens.inf is missing" }
$list = 'vendor\etc\sensors\config\json.lst'; $reg = 'mnt\vendor\persist\sensors\registry'
if ($Fresh -or !(Test-Path "$to\$list")) {
  if (!(Test-Path $From)) { throw "$From is missing. Make it on your phone's Android, see POST-INSTALL step 11" }
  $names = @(& tar.exe -tf $From); if ($LASTEXITCODE) { throw "$From is not a readable tar file" }
  $bad = @($names | Where-Object { $_ -notmatch '^(\./)?(vendor/etc/sensors|mnt/vendor/persist/sensors)(/|$)' -or $_ -match '\.\.(/|$)' })
  if ($bad.Count) { throw "$From has files that do not belong there, for example: $($bad[0])" }
  if (!($names -match 'vendor/etc/sensors/config/json\.lst$')) { throw 'config/json.lst is not in it. Some custom ROMs leave it out: take the folder from the stock firmware.' }
  if (!($names -match 'persist/sensors/registry/')) { throw 'mnt/vendor/persist/sensors is not in it. It is only readable with root.' }
  New-Item -ItemType Directory -Force $to | Out-Null
  & tar.exe -xf $From -C $to; if ($LASTEXITCODE) { throw 'unpacking failed' }   # keeps the files' dates: the sensor firmware compares them
}
if (!(Test-Path "$to\$list") -or !(Test-Path "$to\$reg")) { throw "$to is not complete" }
"sensor settings: $(@(Get-ChildItem -Recurse -File $to).Count) files"
Set-ItemProperty $k Sens 1 -Type DWord; Set-ItemProperty $k SensFs 1 -Type DWord; Set-ItemProperty $k SfTry 0 -Type DWord
$have = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'root\nxsens' }
& $dc $(if ($have) { 'update' } else { 'install' }) "$Pkg\nxsens.inf" root\nxsens | Out-Null; "nxsens -> $LASTEXITCODE (0 = done, 1 = done after a restart)"
Write-VolumeCache C
'Restart the phone now. Then turn it: the picture should follow. If not, check Settings > System > Display > Rotation lock.'
