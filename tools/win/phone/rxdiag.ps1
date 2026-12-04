$b=(Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters).HttRxDiag
$w=38*4
for($r=0;$r -lt 13;$r++){ $o=@(); for($i=0;$i -lt 14;$i++){ $o += [BitConverter]::ToUInt32($b,$r*$w+$i*4) }; "ring$r " + ($o -join ' ') }
