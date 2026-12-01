# Read-only copy of modem_a (disk 4 partition 6, Wi-Fi firmware) to a file. Never opens the disk for writing.
$ErrorActionPreference = 'Stop'
$p = Get-Partition -DiskNumber 4 -PartitionNumber 6
if ($p.Offset -ne 19947520 -or $p.Size -lt 300MB -or $p.Size -gt 400MB) { throw "unexpected modem_a geometry: $($p.Offset) $($p.Size)" }
Add-Type -TypeDefinition @"
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class RawRead {
  [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  static extern SafeFileHandle CreateFile(string n, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr t);
  public static FileStream Open(string path) {
    var h = CreateFile(path, 0x80000000u, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
    if (h.IsInvalid) throw new IOException("open failed: " + Marshal.GetLastWin32Error());
    return new FileStream(h, FileAccess.Read, 1048576);
  }
}
"@
$fs = [RawRead]::Open('\\.\PhysicalDrive4')
$out = [IO.File]::Create('C:\Users\nx\modem_a.img')
try {
  $fs.Position = $p.Offset; $left = $p.Size; $b = New-Object byte[] 1048576
  while ($left -gt 0) { $n = $fs.Read($b, 0, [int][Math]::Min(1048576, $left)); if ($n -le 0) { throw 'short read' }; $out.Write($b, 0, $n); $left -= $n }
} finally { $out.Close(); $fs.Close() }
"size $((Get-Item C:\Users\nx\modem_a.img).Length) sha $((Get-FileHash C:\Users\nx\modem_a.img).Hash)"
