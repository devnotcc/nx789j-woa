$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
"Phase=$($p.Phase) Version=$('{0:x}' -f $p.Version) IoTotal=$($p.IoTotal) Writes=$($p.Writes) Reads=$($p.Reads) Evt=$($p.EvtDelivered) Bad=$($p.BadIoctl) SetVer=$($p.BthxSetVersion) RxPkts=$($p.RxPkts)"
if ($p.PnpLog) { "PnpLog: " + (($p.PnpLog | % { '{0:x2}' -f $_ }) -join ' ') }
if ($p.IoLog) {
  $b = $p.IoLog
  for ($i = 0; $i -lt $b.Length; $i += 16) {
    $v = 0..3 | % { [BitConverter]::ToUInt32($b, $i + 4*$_) }
    "Io {0,2} maj={1:x2} code={2:x8} in={3} out={4}" -f ($v[0] -band 0xffffff), ($v[0] -shr 24), $v[1], $v[2], $v[3]
  }
}
Get-PnpDevice | Where-Object { $_.InstanceId -match 'NXBT|^BTH' } | Format-Table Status,Problem,Present,Class,FriendlyName -AutoSize | Out-String -Width 200
"Ticks=$($p.Ticks) WStep=$($p.WStep) ChildD0=$($p.ChildD0) ChildD0Exit=$($p.ChildD0Exit) RCount=$($p.RCount)"
if ($p.QiLog) {
  $q = $p.QiLog
  for ($i = 0; $i -lt $q.Length; $i += 20) {
    $g = New-Object Guid (,[byte[]]$q[$i..($i+15)])
    "QI {0} size={1} ver={2}" -f $g, [BitConverter]::ToUInt16($q,$i+16), [BitConverter]::ToUInt16($q,$i+18)
  }
}
$id = (Get-PnpDevice | Where-Object { $_.InstanceId -match '^NXBT' -and $_.Present }).InstanceId
if ($id) { "child DevNodeStatus=0x{0:x}" -f (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_DevNodeStatus).Data }
