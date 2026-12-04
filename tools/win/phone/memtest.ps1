# memtest.ps1: fill most free RAM with a per-block pattern, verify twice; reports errors + WHEA events
param([int]$LeaveMB = 600)
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class MT {
  [DllImport("kernel32.dll")] static extern IntPtr VirtualAlloc(IntPtr a, UIntPtr s, uint t, uint p);
  [DllImport("kernel32.dll")] static extern bool VirtualLock(IntPtr a, UIntPtr s);
  public static IntPtr Alloc(long mb) { return VirtualAlloc(IntPtr.Zero, (UIntPtr)(ulong)(mb << 20), 0x3000, 4); }
  public static unsafe void Fill(IntPtr p, long mb, ulong seed) { ulong* q = (ulong*)p; long n = (mb << 20) / 8;
    for (long i = 0; i < n; i++) q[i] = ((ulong)i * 0x9E3779B97F4A7C15UL) ^ seed; }
  public static unsafe long Check(IntPtr p, long mb, ulong seed) { ulong* q = (ulong*)p; long n = (mb << 20) / 8, bad = 0;
    for (long i = 0; i < n; i++) if (q[i] != (((ulong)i * 0x9E3779B97F4A7C15UL) ^ seed)) bad++; return bad; }
}
"@ -CompilerParameters (New-Object System.CodeDom.Compiler.CompilerParameters -Property @{CompilerOptions='/unsafe'})
$free = [int]((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory / 1KB)
$total = $free - $LeaveMB; $blk = 256; $n = [int]($total / $blk)
"free $free MB, testing $($n*$blk) MB in $n blocks"
$ps = @(); for ($i=0; $i -lt $n; $i++) { $p = [MT]::Alloc($blk); if ($p -eq [IntPtr]::Zero) { break }; [MT]::Fill($p, $blk, [uint64]$i + 0xA5A5); $ps += $p }
"filled $($ps.Count) blocks; free now $([int]((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory / 1KB)) MB"
foreach ($pass in 1,2) { $bad = 0; for ($i=0; $i -lt $ps.Count; $i++) { $bad += [MT]::Check($ps[$i], $blk, [uint64]$i + 0xA5A5) }; "pass $pass errors $bad" }
$w = Get-WinEvent -FilterHashtable @{LogName='System'; ProviderName='Microsoft-Windows-WHEA-Logger'; StartTime=(Get-Date).AddHours(-3)} -ErrorAction SilentlyContinue
"WHEA events (3h): $(@($w).Count)"
