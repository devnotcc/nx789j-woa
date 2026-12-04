# status of the NX Wi-Fi adapter without printing addresses beyond scope
$a = Get-NetAdapter -Name 'NX Wi-Fi'
"adapter: $($a.Status) $($a.LinkSpeed)"
$ip = Get-NetIPAddress -InterfaceAlias 'NX Wi-Fi' -AddressFamily IPv4 -ErrorAction SilentlyContinue
foreach ($i in $ip) { $o = $i.IPAddress.Split('.'); "ipv4: $($o[0]).$($o[1]).x.x /$($i.PrefixLength) origin=$($i.PrefixOrigin) state=$($i.AddressState)" }
$gw = Get-NetRoute -InterfaceAlias 'NX Wi-Fi' -DestinationPrefix 0.0.0.0/0 -ErrorAction SilentlyContinue
"gateway routes: $(@($gw).Count)"
$s = Get-NetAdapterStatistics -Name 'NX Wi-Fi'
"stats: sent=$($s.SentUnicastPackets)+$($s.SentBroadcastPackets)b+$($s.SentMulticastPackets)m recv=$($s.ReceivedUnicastPackets)+$($s.ReceivedBroadcastPackets)b+$($s.ReceivedMulticastPackets)m"
$p = Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
"phase: $($p.ConnectPhase) status: 0x{0:x}" -f $p.ConnectStatus
if ($p.LinkStats) { $b=$p.LinkStats; $n=@('txq','txdrop','txsent','txfail','rxdeliv','rxnomini','hello','announce','bound','eapolrx','rekey'); $o=@(); for($i=0;$i -lt $b.Length/4;$i++){ $o+= "$($n[$i])=$([BitConverter]::ToUInt32($b,4*$i))" }; "link: " + ($o -join ' ') }
