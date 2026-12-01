# boot_a access from Windows on the NX789J (disk 4 = UFS LUN4, partition 12, sector 113318 x 4096).
#   boota.ps1                      read-only: print SHA256 of boot_a
#   boota.ps1 -Write img -Sha hex  write img (must be exactly 96 MiB and match -Sha), then read back and verify
param([string]$Write = '', [string]$Sha = '')
$ErrorActionPreference = 'Stop'
$SIZE = 100663296; $OFF = 464150528
$p = Get-Partition -DiskNumber 4 -PartitionNumber 12
if ($p.Offset -ne $OFF -or $p.Size -ne $SIZE) { throw "unexpected boot_a geometry: $($p.Offset) $($p.Size)" }
Add-Type -TypeDefinition @"
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class RawDisk {
  [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  static extern SafeFileHandle CreateFile(string n, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr t);
  public static FileStream Open(string path, bool write) {
    var h = CreateFile(path, write ? 0xC0000000u : 0x80000000u, 3, IntPtr.Zero, 3, 0x80000000u /* write-through */, IntPtr.Zero);
    if (h.IsInvalid) throw new IOException("open " + path + " failed: " + Marshal.GetLastWin32Error());
    return new FileStream(h, write ? FileAccess.ReadWrite : FileAccess.Read, 1048576);
  }
}
"@
$disk = '\\.\PhysicalDrive4'
function Hash-Bytes([byte[]]$b) { (([Security.Cryptography.SHA256]::Create().ComputeHash($b)) | % { $_.ToString('x2') }) -join '' }
function Read-BootA {
  $fs = [RawDisk]::Open($disk, $false)
  try {
    $fs.Position = $OFF; $b = New-Object byte[] $SIZE; $got = 0
    while ($got -lt $SIZE) { $n = $fs.Read($b, $got, [Math]::Min(1048576, $SIZE - $got)); if ($n -le 0) { throw 'short read' }; $got += $n }
    return ,$b
  } finally { $fs.Close() }
}
if (-not $Write) { "boot_a $(Hash-Bytes (Read-BootA))"; return }
$img = [IO.File]::ReadAllBytes((Resolve-Path $Write))
if ($img.Length -ne $SIZE) { throw "image size $($img.Length) != $SIZE" }
if ((Hash-Bytes $img) -ne $Sha.ToLower()) { throw 'image SHA256 mismatch - nothing written' }
if ([Text.Encoding]::ASCII.GetString($img, 0, 8) -ne 'ANDROID!') { throw 'not a boot image' }
"before $(Hash-Bytes (Read-BootA))"
$fs = [RawDisk]::Open($disk, $true)
try { $fs.Position = $OFF; $at = 0; while ($at -lt $SIZE) { $fs.Write($img, $at, 1048576); $at += 1048576 }; $fs.Flush() } finally { $fs.Close() }
$after = Hash-Bytes (Read-BootA)
"after  $after"
if ($after -ne $Sha.ToLower()) { throw 'VERIFY MISMATCH' } else { 'VERIFY OK' }
