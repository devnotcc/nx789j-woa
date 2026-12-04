$b=(Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters).LinkTxHist
if(-not $b){'no LinkTxHist';exit}
$h=@(); for($i=0;$i -lt $b.Length;$i+=4){ $h+=[BitConverter]::ToUInt32($b,$i) }
"frames=$($h[42]) ok=$($h[37]) timeout=$($h[0]) busy=$($h[1]) notready=$($h[2]) other=$($h[3]) othersrc=$($h[36]) ucastfail=$($h[43])"
"tqm reasons: " + (($h[4..19] | ForEach-Object -Begin {$i=0} -Process { if($_){"r$i=$_"}; $i++ }) -join ' ')
"fw status:  " + (($h[20..35] | ForEach-Object -Begin {$i=0} -Process { if($_){"s$i=$_"}; $i++ }) -join ' ')
"latency avg=$([math]::Round($h[40]/[math]::Max(1,$h[42])/10,2))ms max=$($h[41]/10)ms lastfail info0={0:x8} w3={1:x8}" -f $h[38],$h[39]
