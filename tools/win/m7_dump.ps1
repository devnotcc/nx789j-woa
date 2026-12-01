# m7_dump.ps1 : decode nxpeach mode 6 QMI memory request + message log (raw dwords / hex)
$p = Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
foreach ($n in 'QmiMemory', 'QmiMessages') {
  $b = [byte[]]$p.$n; if (!$b) { continue }
  "$n ($($b.Length) bytes):"
  for ($o = 0; $o -lt $b.Length; $o += 32) { '{0:x4}: ' -f $o + ((0..7 | Where-Object { $o + 4 * $_ + 4 -le $b.Length } | ForEach-Object { '{0:x8}' -f [BitConverter]::ToUInt32($b, $o + 4 * $_) }) -join ' ') }
}
