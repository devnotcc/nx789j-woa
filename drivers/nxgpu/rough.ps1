# Runs on the phone with the driver at stage 12: private memory, forbidden registers, recovery. Prints what happened.
param([switch]$Hang)
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Collections.Generic; using Microsoft.Win32.SafeHandles;
public class NxGpu {
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern SafeFileHandle CreateFileW(string n, uint a, uint s, IntPtr p, uint c, uint f, IntPtr t);
  [DllImport("kernel32.dll", SetLastError=true)] static extern bool DeviceIoControl(SafeFileHandle h, uint c, byte[] i, int il, byte[] o, int ol, out int r, IntPtr v);
  SafeFileHandle h; public int Err;
  public NxGpu() { h = CreateFileW(@"\\.\nxgpu", 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero); if (h.IsInvalid) throw new Exception("open " + Marshal.GetLastWin32Error()); }
  public void Close() { h.Close(); }
  bool Io(uint n, byte[] i, byte[] o) { int r; bool ok = DeviceIoControl(h, (0x8A30u << 16) | (3u << 14) | ((0x800 + n) << 2), i, i.Length, o, o.Length, out r, IntPtr.Zero); Err = ok ? 0 : Marshal.GetLastWin32Error(); return ok; }
  public uint[] Info() { var o = new byte[36]; Io(0, new byte[4], o); var u = new uint[9]; Buffer.BlockCopy(o, 0, u, 0, 36); return u; }
  public ulong[] Alloc(uint size) { var o = new byte[16]; if (!Io(1, BitConverter.GetBytes(size), o)) return null; return new ulong[] { BitConverter.ToUInt64(o, 0), BitConverter.ToUInt64(o, 8) }; }
  public bool Free(ulong va) { return Io(2, BitConverter.GetBytes(va), new byte[4]); }
  public uint Submit(ulong va, uint words) { var i = new byte[12]; BitConverter.GetBytes(va).CopyTo(i, 0); BitConverter.GetBytes(words).CopyTo(i, 8); var o = new byte[4]; return Io(3, i, o) ? BitConverter.ToUInt32(o, 0) : 0; }
  public bool Wait(uint f, uint ms) { var i = new byte[8]; BitConverter.GetBytes(f).CopyTo(i, 0); BitConverter.GetBytes(ms).CopyTo(i, 4); return Io(4, i, new byte[4]); }
  static uint Par(uint v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; return (0x9669u >> (int)(v & 15)) & 1; }
  public static uint Pkt(uint op, uint n) { return 7u << 28 | n | Par(n) << 15 | op << 16 | Par(op) << 23; }
  public static unsafe void Dummy() { }
  public static void W(ulong p, int i, uint v) { Marshal.WriteInt32((IntPtr)(long)p, 4 * i, (int)v); }
  public static uint R(ulong p, int i) { return (uint)Marshal.ReadInt32((IntPtr)(long)p, 4 * i); }
  // jobs: each writes its own number to its own word
  public string Many(ulong[] cb, ulong[] d, int n) {
    int bad = 0; uint f = 0; for (int i = 0; i < n; i++) W(d[1], i, 0);
    var t = System.Diagnostics.Stopwatch.StartNew();
    for (int i = 0; i < n; i++) { ulong a = d[0] + (ulong)(4 * i); int o = 4 * i;
      W(cb[1], o, Pkt(0x3D, 3)); W(cb[1], o + 1, (uint)a); W(cb[1], o + 2, (uint)(a >> 32)); W(cb[1], o + 3, 0xC0DE0000u + (uint)i);
      f = Submit(cb[0] + (ulong)(4 * o), 4); if (f == 0) return "submit " + i + " failed " + Err; }
    bool w = Wait(f, 5000); double ms = t.Elapsed.TotalMilliseconds;
    for (int i = 0; i < n; i++) if (R(d[1], i) != 0xC0DE0000u + (uint)i) bad++;
    return n + " jobs, wait " + w + ", wrong words " + bad + ", " + (1000 * ms / n).ToString("0") + " us each"; }
  // the core copies a whole buffer
  public string Copy(ulong[] cb, ulong[] s, ulong[] d, uint bytes) {
    int n = (int)(bytes / 4), bad = 0; var x = new int[n]; for (int i = 0; i < n; i++) x[i] = (int)(i * 2654435761u); Marshal.Copy(x, 0, (IntPtr)(long)s[1], n);
    W(cb[1], 0, Pkt(0x75, 5)); W(cb[1], 1, (uint)n); W(cb[1], 2, (uint)s[0]); W(cb[1], 3, (uint)(s[0] >> 32)); W(cb[1], 4, (uint)d[0]); W(cb[1], 5, (uint)(d[0] >> 32));
    var t = System.Diagnostics.Stopwatch.StartNew(); uint f = Submit(cb[0], 6); bool w = Wait(f, 5000); double ms = t.Elapsed.TotalMilliseconds;
    var y = new int[n]; Marshal.Copy((IntPtr)(long)d[1], y, 0, n); for (int i = 0; i < n; i++) if (x[i] != y[i]) bad++;
    return "copy " + bytes / 1024 + " KB, wait " + w + " err " + Err + ", wrong words " + bad + ", " + ms.ToString("0.00") + " ms = " + (bytes / 1048576.0 / ms * 1000).ToString("0") + " MB/s"; }
}
'@.Replace('  public static unsafe void Dummy() { }', '')

$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
function U { (Get-ItemProperty $k).Ups }
function P($op, $n) { [NxGpu]::Pkt([uint32]$op, [uint32]$n) }
function Job($g, $cb, $w) { for ($i = 0; $i -lt $w.Count; $i++) { [NxGpu]::W($cb[1], $i, [uint32]$w[$i]) }; $f = $g.Submit($cb[0], [uint32]$w.Count); if (!$f) { return "refused $($g.Err)" }; $r = $g.Wait($f, 5000); "wait $r err $($g.Err) dead $($g.Info()[2])" }
$t = Get-Date; $g = New-Object NxGpu; $cb = $g.Alloc(65536); $a = $g.Alloc(4MB); $b = $g.Alloc(4MB)
"buffers " + (($cb[0], $a[0], $b[0] | % { $_.ToString('x') }) -join ' ')
$g.Many($cb, $a, 1); "power up + first job " + [int]((Get-Date) - $t).TotalMilliseconds + " ms, ups $(U)"
$g.Many($cb, $a, 1000); $g.Copy($cb, $a, $b, 4MB - 16)
# another client: same addresses, other memory
$h = New-Object NxGpu; $hc = $h.Alloc(65536); $ha = $h.Alloc(4MB)
"second client: same address " + ($ha[0] -eq $a[0]); $h.Many($hc, $ha, 100); [NxGpu]::W($a[1], 5, 0x11111111); [NxGpu]::W($ha[1], 5, 0x22222222)
$lo = [uint32]($a[0] -band 0xFFFFFFFFL); $hi = [uint32]($a[0] -shr 32); $cp = @((P 0x73 5), 0, ($lo + 256), $hi, ($lo + 20), $hi)
"  first reads its own:  " + (Job $g $cb $cp) + " -> " + [NxGpu]::R($a[1], 64).ToString('x')
"  second reads its own: " + (Job $h $hc $cp) + " -> " + [NxGpu]::R($ha[1], 64).ToString('x')
$sw = [Diagnostics.Stopwatch]::StartNew(); for ($n = 0; $n -lt 50; $n++) { $f = $g.Submit($cb[0], 6); $f = $h.Submit($hc[0], 6) }; $w = $h.Wait($f, 3000); "  100 changes between them: $w, " + [int]$sw.Elapsed.TotalMilliseconds + " ms"
$big = 0; $l = @(); while ($big -lt 40) { $x = $h.Alloc(128MB); if (!$x) { break }; $l += ,$x; $big++ }
"big buffers: $big x 128 MB"; foreach ($x in $l) { $null = $h.Free($x[0]) }; "  again " + [bool]($h.Alloc(1024MB))
function Fresh($n) { $script:g.Close(); $script:g = New-Object NxGpu; $script:cb = $script:g.Alloc(65536); $script:a = $script:g.Alloc(4MB); "  new client after ${n}: " + $script:g.Many($script:cb, $script:a, 100) + ", ups $(U)" }
"driver's own memory, write: " + (Job $g $cb @((P 0x3D 3), 0x01301100, 0, 0x7)); Fresh 'that'
"  the other client: " + $h.Submit($hc[0], 6) + " err " + $h.Err
"register write (0x0816): " + (Job $g $cb @(0x48081681, 0)); Fresh 'that'
"nobody's address: " + (Job $g $cb @((P 0x3D 3), 0x2F000000, 0, 1)); Fresh 'that'
if ($Hang) { "endless job: " + (Job $g $cb @((P 0x3C 6), 0x13, ($lo + 4096), $hi, 0x12345678, ([uint32]::MaxValue), 16)); Fresh 'that' }
$g.Close(); $h.Close(); Start-Sleep 7; $p = Get-ItemProperty $k; "idle: mark $($p.Mark) (100 = off) undo $($p.UndoOk) kept $($p.KeptMemory)"
