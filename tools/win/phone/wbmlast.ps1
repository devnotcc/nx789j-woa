$b=(Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters).DpWbmLast
for($i=0;$i -lt $b.Length;$i+=32){ $w=@(); for($j=0;$j -lt 8;$j++){ $w+= '{0:x8}' -f [BitConverter]::ToUInt32($b,$i+4*$j) }; $w -join ' ' }
