# Wait for the UEFI, fetch the live ESP, add files under \EFI\nx, flash it back. Reads the current ESP first so Windows'
# BCD changes are kept.   .\esp_add.ps1 -Files live\win1\UsbHost.efi
param([string[]]$Files, [int]$WaitSec = 3600, [string[]]$Delete = @())
$D = 'C:\zte\woa-redmagic\live\esp_upd'; New-Item -ItemType Directory -Force $D | Out-Null
$t = Get-Date
while (-not ((fastboot devices 2>$null) -match 'fastboot')) {
  if (((Get-Date) - $t).TotalSeconds -gt $WaitSec) { 'UEFI never appeared'; exit 1 }
  Start-Sleep 2
}
"UEFI up $(Get-Date -f HH:mm:ss)"
Remove-Item "$D\esp.img", "$D\esp.simg" -EA SilentlyContinue
fastboot fetch esp "$D\esp.img" 2>&1 | Select -Last 3
if (-not (Test-Path "$D\esp.img")) { 'fetch failed'; exit 1 }
Copy-Item "$D\esp.img" "$D\esp_before_$(Get-Date -f HHmmss).img"
foreach ($f in $Files) {
  $w = (Resolve-Path $f).Path.Replace('C:\', '/mnt/c/').Replace('\', '/')
  wsl -e mcopy -o -i /mnt/c/zte/woa-redmagic/live/esp_upd/esp.img $w ::/EFI/nx/
}
foreach ($n in $Delete) { wsl -e mdel -i /mnt/c/zte/woa-redmagic/live/esp_upd/esp.img "::/EFI/nx/$n" }
wsl -e mdir -i /mnt/c/zte/woa-redmagic/live/esp_upd/esp.img ::/EFI/nx/
wsl -e img2simg /mnt/c/zte/woa-redmagic/live/esp_upd/esp.img /mnt/c/zte/woa-redmagic/live/esp_upd/esp.simg 4096
fastboot flash esp "$D\esp.simg" 2>&1 | Select -Last 4
"done $(Get-Date -f HH:mm:ss)"
