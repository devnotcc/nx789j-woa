$b=(Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters).LinkTxLog
$cls=@('ucast','bcast','mcast')
for($i=0;$i -lt $b.Length;$i+=20){ $w=@(); for($j=0;$j -lt 5;$j++){ $w+= [BitConverter]::ToUInt32($b,$i+4*$j) }
 '{0} type=0x{1:x4} proto={2} port={3} len={4} st=0x{5:x8} info0=0x{6:x8} w3=0x{7:x8}' -f $cls[($w[0]-shr 8)-band 3],($w[0]-shr 16),($w[0]-band 255),($w[1]-shr 16),($w[1]-band 65535),$w[2],$w[3],$w[4] }
