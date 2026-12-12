$p=Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
$p.PSObject.Properties | ? { $_.Name -match '^(Mhi|Rst|Bhi)' -and $_.Name -notmatch 'Samples$|BhiAtEnd|Armed$' } | % { if ($_.Value -is [byte[]]) { '{0}=<{1} bytes>' -f $_.Name,$_.Value.Length } else { '{0}={1}' -f $_.Name,$_.Value } }
$s=$p.MhiSamples; if ($s) { for ($i=0; $i -lt $s.Length; $i+=28) { $v=0..6|%{[BitConverter]::ToUInt32($s,$i+4*$_)}; 'S stage={0} ms={1} ctrl={2:x} st={3:x} ee={4} bhie={5:x} isr={6}' -f $v } }
