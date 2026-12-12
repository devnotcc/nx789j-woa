# PC-side watcher: whenever the NX789J lands in ZTE crash-dump mode (QUSB_BULK 19D2:0112, e.g. after an nxwdt
# watchdog bite or a secure bus fault), attach it to WSL and send Sahara RESET so it reboots on its own
# (-> UEFI -> Windows tile auto-boots). Needs the phone on a USB cable to this PC. Runs until killed; log in live\dumpwatch.log.
param([string]$Log = 'C:\zte\woa-redmagic\live\dumpwatch.log')
$u = 'C:\Program Files\usbipd-win\usbipd.exe'
function L($m) { $l = "$(Get-Date -Format s) $m"; Add-Content $Log $l; $l }
L "dumpwatch start (pid $PID)"
while ($true) {
  if (& $u list 2>$null | Select-String '19d2:0112') {
    L "dump mode seen"
    for ($i = 0; $i -lt 5; $i++) {
      & $u attach --wsl --hardware-id 19d2:0112 2>&1 | Out-Null
      $o = wsl -u root -e env SAHARA_CHUNK=0x1000 PYTHONPATH=/home/dev/.local/lib/python3.12/site-packages python3 /mnt/c/zte/woa-redmagic/tools/sahara_dump.py 2>&1
      L "sahara rc=$LASTEXITCODE $(($o | Select-Object -Last 2) -join ' | ')"
      if ($LASTEXITCODE -eq 0) { break }
      Start-Sleep 3
    }
    Start-Sleep 20
  }
  Start-Sleep 2
}
