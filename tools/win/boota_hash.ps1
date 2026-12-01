# Read-only: SHA256 of boot_a (disk 4, partition 12, offset 464150528 = LUN4 sector 113318 x 4096)
$p = Get-Partition -DiskNumber 4 -PartitionNumber 12
if ($p.Offset -ne 464150528 -or $p.Size -ne 100663296) { throw "unexpected boot_a geometry: $($p.Offset) $($p.Size)" }
$fs = New-Object IO.FileStream('\.\PhysicalDrive4', 'Open', 'Read', 'ReadWrite')
try {
  $fs.Position = $p.Offset; $sha = [Security.Cryptography.SHA256]::Create(); $buf = New-Object byte[] 1048576; $left = $p.Size
  while ($left -gt 0) { $n = $fs.Read($buf, 0, [Math]::Min($buf.Length, $left)); if ($n -le 0) { throw 'short read' }; [void]$sha.TransformBlock($buf, 0, $n, $null, 0); $left -= $n }
  [void]$sha.TransformFinalBlock($buf, 0, 0); 'boot_a ' + (($sha.Hash | % { $_.ToString('x2') }) -join '')
} finally { $fs.Close() }
