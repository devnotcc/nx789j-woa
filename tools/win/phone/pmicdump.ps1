$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
$d = $p.PmicDump
$lines = for ($i = 0; $i + 8 -lt $d.Length; $i += 9) { '{0:x3} t={1:x2} s={2:x2} st={3:x2} en={4:x2} mv={5} mode={6:x2}' -f ($d[$i] -bor ([int]$d[$i+1] -shl 8)), $d[$i+2], $d[$i+3], $d[$i+4], $d[$i+5], ($d[$i+6] -bor ([int]$d[$i+7] -shl 8)), $d[$i+8] }
$lines | Set-Content C:\peach-stage1\pmicdump.txt
"lines=$($lines.Count)"
