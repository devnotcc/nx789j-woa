# Runs on the phone: keeps the GPU on (stage 11) and checks jobs from a normal program. -Bad also tries a forbidden address, -Hang a job that never ends.
param([switch]$Bad, [switch]$Hang, [int]$Jobs = 300)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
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
function Up { Set-ItemProperty $k Stage 11 -Type DWord; Set-ItemProperty $k Arm 11 -Type DWord; $s = sc.exe start nxgpu; $p = Get-ItemProperty $k; "up: result 0x$($p.Result.ToString('x')) mark $($p.Mark) word 0x$($p.CoreWord.ToString('x'))"; if ($p.Mark -ne 200) { sc.exe stop nxgpu | Out-Null; exit 1 } }
function Down { $s = sc.exe stop nxgpu; $rc = $LASTEXITCODE; Start-Sleep -Milliseconds 300; $p = Get-ItemProperty $k; "down: mark $($p.Mark) undo $($p.UndoOk) stop $($p.StopOk) slumber $($p.Slumber) sleep $($p.RsccSleep) forced $($p.CoreForced) kept $($p.KeptMemory) dead $($p.Dead) rc $rc" }
Up
$g = New-Object NxGpu
$cb = $g.Alloc(65536); $a = $g.Alloc(4MB); $b = $g.Alloc(4MB)
"buffers at " + (($cb[0], $a[0], $b[0] | % { $_.ToString('x') }) -join ' ')
$g.Many($cb, $a, $Jobs)
$g.Copy($cb, $a, $b, 64KB); $g.Copy($cb, $a, $b, 4MB - 16)
"job outside its buffers: number " + $g.Submit(0x1000000, 4) + " err " + $g.Err
"free " + $g.Free($b[0]) + ", new " + ($g.Alloc(1MB))[0].ToString('x')
$i = $g.Info(); "info: dead $($i[2]) last $($i[3]) done $($i[4]) temp $($i[5]/10)"
Start-Sleep 2
$i = $g.Info(); "after 2 s idle: dead $($i[2]) temp $($i[5]/10)"
if ($Bad) {
  [NxGpu]::W($cb[1], 0, [NxGpu]::Pkt(0x3D, 3)); [NxGpu]::W($cb[1], 1, 0x2F000000); [NxGpu]::W($cb[1], 2, 0); [NxGpu]::W($cb[1], 3, 1)
  "bad address: job " + $g.Submit($cb[0], 4); "wait " + $g.Wait($g.Info()[3], 3000) + " err " + $g.Err
  Start-Sleep -Milliseconds 500
  $i = $g.Info(); "info: dead $($i[2]) fault 0x$($i[6].ToString('x')) at 0x$($i[8].ToString('x'))_$($i[7].ToString('x8'))"
}
if ($Hang) {     # waits for a word that never comes
  $j = [NxGpu]::Pkt(0x3C, 6), 0x13, [uint32]($a[0] -band 0xFFFFFFFFL), 0, 0x12345678, ([uint32]::MaxValue), 16
  [NxGpu]::W($a[1], 0, 0)
  for ($n = 0; $n -lt 7; $n++) { [NxGpu]::W($cb[1], $n, [uint32]$j[$n]) }
  $t = Get-Date; $f = $g.Submit($cb[0], 7); "endless job $f, wait " + $g.Wait($f, 6000) + " err " + $g.Err + " after " + [int]((Get-Date) - $t).TotalMilliseconds + " ms"
  $i = $g.Info(); "info: dead $($i[2]) last $($i[3]) fault 0x$($i[6].ToString('x'))"
}
$g.Close()
Down
