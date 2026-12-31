# power_install.ps1: updates buttons (nxkeys), battery (nxbatt) and CPU scaling (nxclk) and stops Windows from hibernating by itself.
# Runs on the phone as administrator, on a phone where these drivers are installed already (POST-INSTALL steps 3, 4 and 7). Restart afterwards.
#   -Pkg <folder>  the unzipped drivers release (has "drivers" and "services")    -Hibernate  leave Windows' hibernation as it is
param([string]$Pkg = 'C:\nx', [switch]$Hibernate)
$ErrorActionPreference = 'Stop'
if (!([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Start PowerShell as administrator' }
$dc = 'C:\peach-stage1\nxwlan\devcon.exe'; $drv = 'C:\Windows\System32\drivers'
if (!(Test-Path $dc)) { throw "$dc is missing (devcon from the WDK, see POST-INSTALL step 0)" }
foreach ($f in 'drivers\nxkeys\nxkeys.inf', 'drivers\nxbatt\nxbatt.inf', 'services\nxclk.sys') { if (!(Test-Path "$Pkg\$f")) { throw "$Pkg\$f is missing" } }
foreach ($d in 'nxkeys', 'nxbatt') {
  $have = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains "root\$d" }
  if (!$have) { "$d is not installed yet, left out (POST-INSTALL steps 3 and 4)"; continue }
  & $dc update "$Pkg\drivers\$d\$d.inf" "root\$d" | Out-Null; "$d update -> $LASTEXITCODE (0 = done, 1 = done after a restart)"
}
if (Get-Service nxclk -ErrorAction SilentlyContinue) {
  # The running driver file cannot be overwritten, but it can be renamed. The new one is used from the next start.
  if ((Get-FileHash "$Pkg\services\nxclk.sys").Hash -ne (Get-FileHash "$drv\nxclk.sys").Hash) {
    Move-Item "$drv\nxclk.sys" "$drv\nxclk.$(Get-Date -Format yyyyMMddHHmmss).old"; Copy-Item "$Pkg\services\nxclk.sys" "$drv\nxclk.sys"
  }
  'nxclk is up to date from the next start'
} else { 'nxclk is not installed yet, left out (POST-INSTALL step 7)' }
if (!$Hibernate) {
  # After about 5 % of battery lost in standby Windows hibernates by itself. On this phone that is a power-off, and the next start may hang.
  powercfg /h off; "hibernation off -> $LASTEXITCODE (back on: powercfg /h on)"
}
Write-VolumeCache C
'Restart the phone now.'
