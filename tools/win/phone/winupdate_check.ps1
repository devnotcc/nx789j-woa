# winupdate_check.ps1: run as administrator on the phone AFTER Windows Update says "restart required" and BEFORE you restart.
#   The UEFI patches Windows' boot loader and kernel while they start (KernelErrataPatcher). It finds its spots by instruction
#   pattern and, in winload, at a fixed place. A new Windows build could move them, and then Windows would not start any more.
#   This script looks for the same spots in the files that are waiting and compares them with the files that run now.
# -BlockDrivers        : also tells Windows Update never to install drivers (it could replace the ones of this project)
# -Winload, -Kernel    : check these two files instead of the waiting ones
param([switch]$BlockDrivers, [string]$Winload, [string]$Kernel)
$ErrorActionPreference = 'Stop'
if ($BlockDrivers) {
  $p = 'HKLM:\SOFTWARE\Policies\Microsoft\Windows\WindowsUpdate'; if (!(Test-Path $p)) { New-Item $p -Force | Out-Null }
  Set-ItemProperty $p ExcludeWUDriversInQualityUpdate 1 -Type DWord
  Set-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\DriverSearching' SearchOrderConfig 0 -Type DWord
  'Windows Update no longer installs drivers.'
}
Add-Type @'
using System; using System.IO; using System.Collections.Generic;
public static class Kep {
  struct Sec { public string Name; public uint Raw, Size, Flags; }
  static List<Sec> Secs(byte[] d) {
    int pe = BitConverter.ToInt32(d, 0x3c), n = BitConverter.ToUInt16(d, pe + 6), s = pe + 24 + BitConverter.ToUInt16(d, pe + 20); var r = new List<Sec>();
    for (int i = 0; i < n; i++) { int q = s + 40 * i; r.Add(new Sec { Name = System.Text.Encoding.ASCII.GetString(d, q, 8).TrimEnd('\0'),
      Size = BitConverter.ToUInt32(d, q + 16), Raw = BitConverter.ToUInt32(d, q + 20), Flags = BitConverter.ToUInt32(d, q + 36) }); }
    return r; }
  static uint[] Words(byte[] d, Sec s) { var w = new uint[s.Size / 4]; Buffer.BlockCopy(d, (int)s.Raw, w, 0, w.Length * 4); return w; }
  // place of the jump function in .text and the instruction after the call, per Windows generation (same table as in the UEFI)
  static readonly string[] N = { "Legacy", "Germanium", "Vibranium", "Selenium", "Bromine", "Krypton", "Rubidium" };
  static readonly int[] O = { 0, 0x80, 0x90, 0x450, 0x4D0, 0x860, 0x9D0 };
  static readonly uint[] T = { 0xD2800002, 0xD2800002, 0xD2800002, 0xD2800002, 0x52800014, 0x52800015, 0x52800015 };
  public static string Winload(string f) {
    byte[] d = File.ReadAllBytes(f); uint[] w = Words(d, Secs(d).Find(s => s.Name == ".text")); int actlr = 0;
    foreach (uint x in w) if ((x & ~0x1Fu) == 0xD5381020) actlr++;
    for (int g = 0; g < N.Length; g++) { int t = O[g] / 4;
      for (int i = t; i + 1 < w.Length; i++) if (w[i] == (0x94000000u | ((uint)(t - i) & 0x3FFFFFF)) && w[i + 1] == T[g]) return "jump function found (" + N[g] + "), " + actlr + " ACTLR read(s)"; }
    return "JUMP FUNCTION NOT FOUND, " + actlr + " ACTLR read(s)"; }
  public static string Kernel(string f) {
    byte[] d = File.ReadAllBytes(f); int a = 0, b = 0, c = 0, e = 0, g = 0;
    foreach (Sec s in Secs(d)) { if ((s.Flags & 0x20000000) == 0) continue; uint[] w = Words(d, s);
      for (int i = 0; i < w.Length; i++) { uint x = w[i], y = x & ~0x1Fu;
        if (x == 0xD5381028) a++; else if (x == 0xD5181028 || x == 0xD5181029) b++; else if (y == 0xD5381020 || y == 0xD5181020) e++;
        else if (x == 0xD53BD2A8) c++; else if (y == 0xD53BD2A0) e++;
        else if ((x == 0x180002D5 || x == 0xD2800003) && i + 3 < w.Length) {
          ulong p = w[i] | (ulong)w[i + 1] << 32, q = w[i + 2] | (ulong)w[i + 3] << 32;
          if ((p == 0xD2800003180002D5 || p == 0xD2800002D2800003) && (q == 0xD2800001D2800002 || (q & ~(1UL << 39)) == 0x18000240D2800001)) g++; } } }
    return "ACTLR " + a + "+" + b + ", AMCNTENSET0 " + c + ", PSCI " + g + ", forms the UEFI does not know " + e; }
}
'@
$sys = 'C:\Windows\System32'; function Ver($f) { [version]((Get-Item $f).VersionInfo.FileVersion -split ' ')[0] }
function Find-Waiting($name) {   # newest copy in the component store that is newer than the one in use
  cmd /c "dir /s /b C:\Windows\WinSxS\$name" 2>$null | Where-Object { $_ -match '\\arm64_' -and $_ -notmatch '\\[fr]\\' } |
    Where-Object { (Ver $_) -gt (Ver "$sys\$name") } | Sort-Object { Ver $_ } | Select-Object -Last 1 }
if (!$Winload) { $Winload = Find-Waiting 'winload.efi' }; if (!$Kernel) { $Kernel = Find-Waiting 'ntoskrnl.exe' }
"In use : boot loader $(Ver "$sys\winload.efi"), kernel $(Ver "$sys\ntoskrnl.exe")"
if (!$Winload -and !$Kernel) { 'No newer boot loader or kernel is waiting: nothing to check.'; exit 0 }
$bad = 0
if ($Winload) { $o = [Kep]::Winload("$sys\winload.efi"); $n = [Kep]::Winload($Winload); "Waiting: boot loader $(Ver $Winload)"; "  now: $o"; "  new: $n"; if ($o -ne $n -or $n -match 'NOT FOUND') { $bad++ } }
if ($Kernel) { $o = [Kep]::Kernel("$sys\ntoskrnl.exe"); $n = [Kep]::Kernel($Kernel); "Waiting: kernel $(Ver $Kernel)"; "  now: $o"; "  new: $n"; if ($o -ne $n) { $bad++ } }
if ($bad) { ''; 'DO NOT RESTART. The patch spots differ, Windows might not start any more. Please open an issue with this output.'; exit 1 }
''; 'OK: the same patch spots are in the new files. You can restart.'; exit 0
