# PC-side watcher: whenever the NX789J lands in ZTE memory-dump mode (19D2:0112, e.g. after an nxwdt watchdog bite or a
# secure bus fault), reset it over its serial port so it restarts on its own. The phone cannot leave that mode by itself.
# Since 2026-12-26 (new PC) direct serial instead of usbipd + WSL (old version: dumpwatch_wsl_20261206.ps1; use
# sahara_dump.py through WSL only to read RAM). Needs the USB cable. Runs until killed; log in live\dumpwatch.log.
param([string]$Log = 'C:\zte\woa-redmagic\live\dumpwatch.log')
function L($m) { $l = "$(Get-Date -Format s) $m"; Add-Content $Log $l; $l }
L "dumpwatch start (pid $PID, serial)"
while ($true) {
  if (Get-PnpDevice -PresentOnly -EA SilentlyContinue | Where-Object InstanceId -like 'USB\VID_19D2&PID_0112*') {
    L 'dump mode seen'; Start-Sleep 3
    $o = & python C:\zte\woa-redmagic\tools\dump_reset_serial.py 2>&1
    L "reset rc=$LASTEXITCODE $(($o | Select-Object -Last 4) -join ' | ')"
    Start-Sleep 5
  }
  Start-Sleep 2
}
