$o=gp HKLM:\SYSTEM\CurrentControlSet\Services\nxucm\Parameters; $b=$o.Log; $n=@{1='status';2='booster restarted';3='clock/tuning set';4='attach';5='detach';6='PHY restarted'}
$r=for($i=0;$i -lt 64;$i++){ $t=[BitConverter]::ToInt64($b,$i*16); if($t){ [pscustomobject]@{t=$t;s="$([DateTime]::FromFileTime($t).ToString('HH:mm:ss.fff')) $($n[[int][BitConverter]::ToUInt32($b,$i*16+8)]) $('{0:x8}' -f [BitConverter]::ToUInt32($b,$i*16+12))"} } }
$r | sort t | % s; "result $($o.RptResult) runs $($o.RptRuns) status $($o.RptStatus) partner $($o.Partner) attached $($o.Attached)"
