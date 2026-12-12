$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
0..15 | ForEach-Object { $n = 'EvtLog{0:d2}' -f $_; if ($p.$n) { "$n " + (($p.$n | ForEach-Object { '{0:x2}' -f $_ }) -join ' ') } }
