# Runs on the phone: a program that uses the GPU is killed in the middle; the driver must clean up after it.
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
$t = gc C:\peach-stage1\live.ps1 -Raw
$i = $t.IndexOf('Add-Type'); $j = $t.IndexOf('function Up')
$t.Substring($i, $j - $i) + @'

$g = New-Object NxGpu; $cb = $g.Alloc(65536); $a = $g.Alloc(4MB); $b = $g.Alloc(4MB)
'ready' | Out-File C:\peach-stage1\kill.txt
while ($true) { [void]$g.Copy($cb, $a, $b, 2MB) }
'@ | Out-File C:\peach-stage1\kill_child.ps1 -Encoding ascii
Remove-Item C:\peach-stage1\kill.txt -EA 0
Set-ItemProperty $k Stage 11 -Type DWord; Set-ItemProperty $k Arm 11 -Type DWord; sc.exe start nxgpu | Out-Null
"up mark " + (Get-ItemProperty $k).Mark
$p = Start-Process powershell -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\kill_child.ps1' -PassThru -WindowStyle Hidden
for ($n = 0; $n -lt 100 -and -not (Test-Path C:\peach-stage1\kill.txt); $n++) { Start-Sleep -Milliseconds 100 }
Start-Sleep 2
"child runs: " + (-not $p.HasExited) + ", dead " + (Get-ItemProperty $k).Dead
Stop-Process $p -Force; $p.WaitForExit(5000) | Out-Null; Start-Sleep -Milliseconds 300
"killed; dead " + (Get-ItemProperty $k).Dead
sc.exe stop nxgpu | Out-Null; Start-Sleep -Milliseconds 300
$q = Get-ItemProperty $k; "down: mark $($q.Mark) undo $($q.UndoOk) slumber $($q.Slumber) kept $($q.KeptMemory) dead $($q.Dead)"
Remove-Item C:\peach-stage1\kill.txt, C:\peach-stage1\kill_child.ps1 -EA 0
