# m5_dump.ps1 : decode nxpeach mode 5 samples (7 dwords each) and the first IPCR packets as hex
$p = Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
$s = [byte[]]$p.MhiSamples
"samples bytes $($s.Length)"
for ($o = 0; $o + 28 -le $s.Length; $o += 28) {
  $d = 0..6 | ForEach-Object { [BitConverter]::ToUInt32($s, $o + 4 * $_) }
  if ($d[0] -eq 0 -and $d[1] -eq 0) { continue }
  'stage {0} t={1}ms ctrl={2:x8} status={3:x8} ee={4} bhie={5:x8} isr={6}' -f $d[0], $d[1], $d[2], $d[3], $d[4], $d[5], $d[6]
}
foreach ($i in 0..3) {
  $b = $p."MhiPacket$i"; if (!$b) { continue }
  "packet $i code $($p."MhiPacket${i}Code") len $($b.Length) len-field $($p."MhiPacket${i}Length")"
  for ($o = 0; $o -lt [Math]::Min($b.Length, 256); $o += 16) { ($b[$o..([Math]::Min($o + 15, $b.Length - 1))] | ForEach-Object { '{0:x2}' -f $_ }) -join ' ' }
}
$p.PSObject.Properties | Where-Object { $_.Name -like 'Mhi*' -and $_.Name -notmatch 'Samples|Packet\d$' } | ForEach-Object { '{0} = {1}' -f $_.Name, $_.Value }
$r = [byte[]]$p.MhiBhiAtEnd
if ($r) {
  'BHI block at end (BAR0 0x100..):'
  for ($o = 0; $o -lt $r.Length; $o += 16) { '{0:x3}: ' -f (0x100 + $o) + ((0..3 | ForEach-Object { '{0:x8}' -f [BitConverter]::ToUInt32($r, $o + 4 * $_) }) -join ' ') }
  'MhiEndMhiStatus = {0:x8}' -f $p.MhiEndMhiStatus
}
