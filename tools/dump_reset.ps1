# Wait for NX789J crash-dump mode (QUSB_BULK 19D2:0112), attach it to WSL via usbipd, send Sahara RESET,
# then wait for our UEFI (COM3). Binding (usbipd bind --force --hardware-id 19d2:0112) was done once as admin.
param([int]$WaitSec = 600, [string]$DumpArgs = '')
if (-not $env:SAHARA_CHUNK) { $env:SAHARA_CHUNK = '0x1000' }
$u = 'C:\Program Files\usbipd-win\usbipd.exe'
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt $WaitSec) {
  if (& $u list 2>$null | Select-String '19d2:0112') { break }
  if (Get-PnpDevice -PresentOnly -EA SilentlyContinue | ? { $_.InstanceId -match 'VID_1209&PID_8750&MI_00' }) { "UEFI already up"; exit 0 }
  Start-Sleep 1
}
"dump mode after $([int]((Get-Date)-$t0).TotalSeconds)s"
for ($i = 0; $i -lt 5; $i++) {
  & $u attach --wsl --hardware-id 19d2:0112 2>&1 | Out-Null
  wsl -u root -e env SAHARA_CHUNK=$env:SAHARA_CHUNK SAHARA_PROBE=$env:SAHARA_PROBE PYTHONPATH=/home/dev/.local/lib/python3.12/site-packages python3 /mnt/c/zte/woa-redmagic/tools/sahara_dump.py $DumpArgs.Split(' ', [StringSplitOptions]::RemoveEmptyEntries) 2>&1 | Tee-Object -Variable so | Out-Host
  if ($LASTEXITCODE -eq 0) { break }
  Start-Sleep 3
}
$t1 = Get-Date
while (((Get-Date) - $t1).TotalSeconds -lt 120) {
  if (Get-PnpDevice -PresentOnly -EA SilentlyContinue | ? { $_.InstanceId -match 'VID_1209&PID_8750&MI_00' }) { "UEFI up $([int]((Get-Date)-$t1).TotalSeconds)s after reset"; exit 0 }
  Start-Sleep 1
}
"UEFI did not come back"; exit 1
