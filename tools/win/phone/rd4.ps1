$p=Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
foreach ($n in 'MhiBhiAtEnd','BhiBefore','BhiAfter','BhiStopped') { $b=$p.$n; if ($b) { $n; $o=@(); for($i=0;$i -lt $b.Length;$i+=4){ $o += ('{0:x8}' -f [BitConverter]::ToUInt32($b,$i)) }; $o -join ' ' } }
