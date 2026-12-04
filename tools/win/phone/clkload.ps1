$def = @"
public static class Chain {
  public static ulong Run(long n) { ulong x = 88172645463325252UL;
    for (long i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; x ^= x << 13; x ^= x >> 7; x ^= x << 17; } return x; }
}
"@
Add-Type -TypeDefinition $def
$jobs = foreach ($c in 1,2,3,4,5,7) { Start-Job -ScriptBlock { param($d,$c) Add-Type -TypeDefinition $d; $q=[Diagnostics.Process]::GetCurrentProcess(); $q.ProcessorAffinity=[IntPtr](1 -shl $c); [Chain]::Run(60000000000) } -ArgumentList $def,$c }
Start-Sleep 5
$p = [Diagnostics.Process]::GetCurrentProcess(); $p.PriorityClass = 'High'
$sw = [Diagnostics.Stopwatch]::StartNew()
while ($sw.Elapsed.TotalSeconds -lt 100) {
  $r = foreach ($c in 0,6) { $p.ProcessorAffinity = [IntPtr](1 -shl $c); [Chain]::Run(1000000) | Out-Null; $s=[Diagnostics.Stopwatch]::StartNew(); [Chain]::Run(200000000) | Out-Null; [int]$s.Elapsed.TotalMilliseconds }
  $k = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxclk'; $t = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxtemp'
  if ($k.SocC10 -ge 1080) { "ABORT soc $($k.SocC10/10)C"; break }
  "{0,4:N0}s core0 {1}ms ({2:N2}GHz) core6 {3}ms ({4:N2}GHz) | L {5}/{6} soc {7}C thr {8} fan {9} batt {10}C" -f $sw.Elapsed.TotalSeconds, $r[0], (2405.1/$r[0]), $r[1], (2405.1/$r[1]), $k.Cur0, $k.Cur1, ($k.SocC10/10), $k.Throttle, $t.FanOn, ($t.BattC10/10)
}
$jobs | Stop-Job; $jobs | Remove-Job -Force
