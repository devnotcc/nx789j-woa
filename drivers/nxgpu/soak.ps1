# Runs on the phone: steady copy jobs for -Seconds, with the temperature.
param([int]$Seconds = 40)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
$t = gc C:\peach-stage1\live.ps1 -Raw; $i = $t.IndexOf('Add-Type'); $j = $t.IndexOf('function Up'); iex $t.Substring($i, $j - $i)
Set-ItemProperty $k Stage 11 -Type DWord; Set-ItemProperty $k Arm 11 -Type DWord; sc.exe start nxgpu | Out-Null
$g = New-Object NxGpu; $cb = $g.Alloc(65536); $a = $g.Alloc(4MB); $b = $g.Alloc(4MB); $n = 0; $bad = 0; $max = 0
$e = (Get-Date).AddSeconds($Seconds)
while ((Get-Date) -lt $e) { $r = $g.Copy($cb, $a, $b, 4MB - 16); $n++; if ($r -notmatch 'wait True err 0, wrong words 0,') { $bad++; $last = $r }; $m = $g.Info(); if ($m[5] -gt $max) { $max = $m[5] }; if ($m[2]) { "dead $($m[2])"; break } }
"$n checked copies of 4 MB in $Seconds s, bad $bad $last, hottest $($max/10) C, dead $($g.Info()[2])"
$g.Close(); sc.exe stop nxgpu | Out-Null; $q = Get-ItemProperty $k; "down: mark $($q.Mark) undo $($q.UndoOk) kept $($q.KeptMemory)"
