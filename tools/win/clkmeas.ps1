# Estimate per-core clock with a dependent integer chain (same Oryon uarch -> time ratio = clock ratio)
Add-Type -TypeDefinition @"
public static class Chain {
  public static ulong Run(long n) { ulong x = 88172645463325252UL;
    for (long i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; x ^= x << 13; x ^= x >> 7; x ^= x << 17; } return x; }
}
"@
$p = [Diagnostics.Process]::GetCurrentProcess(); $p.PriorityClass = 'High'
foreach ($c in 0,5,6,7) {
  $p.ProcessorAffinity = [IntPtr](1 -shl $c); Start-Sleep -Milliseconds 300
  [Chain]::Run(1000000) | Out-Null
  $best = 1e9; foreach ($k in 1..5) { $s=[Diagnostics.Stopwatch]::StartNew(); [Chain]::Run(200000000) | Out-Null; $best=[Math]::Min($best,$s.Elapsed.TotalMilliseconds) }
  "core$c best ms: {0:N1}" -f $best
}
"arch: $env:PROCESSOR_ARCHITECTURE"
