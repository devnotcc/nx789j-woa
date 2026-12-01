# Wait for our UEFI (SunUEFI USB), start the EFI shell via UEFI fastboot, then dump console-ramoops over COM serial.
param([string]$Out = 'C:\zte\woa-redmagic\live\ramoops-bootloop.txt', [int]$WaitSec = 900)
$t0 = Get-Date; $port = $null
while (((Get-Date) - $t0).TotalSeconds -lt $WaitSec) {
  $d = Get-PnpDevice -PresentOnly -EA SilentlyContinue | ? { $_.InstanceId -match 'VID_1209&PID_8750&MI_00' -and $_.FriendlyName -match '\((COM\d+)\)' }
  if ($d) { $port = [regex]::Match($d[0].FriendlyName, 'COM\d+').Value; break }
  Start-Sleep -Milliseconds 500
}
if (-not $port) { "UEFI never appeared"; exit 1 }
"UEFI up on $port after $([int]((Get-Date)-$t0).TotalSeconds)s"
Start-Sleep 3
fastboot oem shell 2>&1 | Select -Last 2
Start-Sleep 4
python C:\zte\woa-redmagic\tools\ramoops_dump.py $port $Out 262144
