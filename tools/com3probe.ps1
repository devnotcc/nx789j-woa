# Wait for the SunUEFI USB serial (VID_1209 PID_8750 MI_00), log everything it prints, and send 'j' then 'k' (= Down, Up in the
# boot menu, VT-UTF8 terminal ConIn) every $Every seconds. Each processed key causes a redraw, which (>=5 s apart)
# prints ChargerLib lines -> the log shows whether the menu loop still consumes ConIn input.
param([string]$Log = 'C:\zte\woa-redmagic\live\uefi-keyprobe.log', [int]$WaitSec = 300, [int]$RunSec = 900, [int]$Every = 20)
$t0 = Get-Date; $port = $null
while (((Get-Date) - $t0).TotalSeconds -lt $WaitSec) {
  $d = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'VID_1209&PID_8750&MI_00' -and $_.FriendlyName -match '\((COM\d+)\)' }
  if ($d) { $port = [regex]::Match($d[0].FriendlyName, 'COM\d+').Value; break }
  Start-Sleep -Milliseconds 500
}
if (-not $port) { "no SunUEFI serial within $WaitSec s"; exit 1 }
"found $port after $([int]((Get-Date)-$t0).TotalSeconds) s"
$sp = New-Object System.IO.Ports.SerialPort $port, 115200
$sp.DtrEnable = $true; $sp.RtsEnable = $true; $sp.ReadTimeout = 200
$ok=$false; for ($i=0; $i -lt 40 -and -not $ok; $i++) { try { $sp.Open(); $ok=$true } catch { Start-Sleep -Milliseconds 500 } }
if (-not $ok) { "could not open $port"; exit 1 }
$w = [System.IO.StreamWriter]::new($Log, $false); $w.AutoFlush = $true
$s0 = Get-Date; $next = 10
try {
  while (((Get-Date) - $s0).TotalSeconds -lt $RunSec) {
    $el = [int]((Get-Date) - $s0).TotalSeconds
    try { $txt = $sp.ReadExisting() } catch { $w.WriteLine("[$el s] PORT GONE: $_"); break }
    if ($txt) { foreach ($l in ($txt -split "`n")) { if ($l.Trim()) { $w.WriteLine("[$el s] " + $l.TrimEnd()) } } }
    if ($el -ge $next) { try { $sp.Write('j'); Start-Sleep -Milliseconds 1500; $sp.Write('k'); $w.WriteLine("[$el s] >>> sent j,k (down+up, focus unchanged)") } catch { $w.WriteLine("[$el s] WRITE FAIL: $_"); break }; $next += $Every }
    Start-Sleep -Milliseconds 100
  }
} finally { $w.Close(); try { $sp.Close() } catch {} }
"done"
