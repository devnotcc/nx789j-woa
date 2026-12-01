$ks = Get-ChildItem -Recurse HKLM:\HARDWARE\RESOURCEMAP
"keys: $($ks.Count)"
$ks | Select -First 40 | % { $_.Name.Substring($_.Name.IndexOf('RESOURCEMAP')) + ' : ' + (($_.GetValueNames()) -join ', ') }
$k = Get-Item 'HKLM:\HARDWARE\RESOURCEMAP\System Resources\Physical Memory' -ErrorAction SilentlyContinue
if ($k) { foreach ($n in $k.GetValueNames()) { $v = $k.GetValue($n); "$n type=$($v.GetType().Name) len=$($v.Length)" } }
