# bursty load: 40 x (300 ms all-core work, 700 ms idle) exercises idle entry/exit + DVFS transitions
$jobs = 1..8 | % { Start-Job { $sw=[Diagnostics.Stopwatch]::StartNew(); while ($sw.Elapsed.TotalSeconds -lt 40) { $t=[Diagnostics.Stopwatch]::StartNew(); while ($t.ElapsedMilliseconds -lt 300) {}; Start-Sleep -Milliseconds 700 } } }
$jobs | Wait-Job -Timeout 90 | Out-Null; $jobs | Remove-Job -Force
"burst test done"
$since = (Get-Date).AddHours(-3)
"WHEA: " + @(Get-WinEvent -FilterHashtable @{LogName='System'; ProviderName='Microsoft-Windows-WHEA-Logger'; StartTime=$since} -ErrorAction SilentlyContinue).Count
"Kernel-Power 41 (unexpected reset): " + @(Get-WinEvent -FilterHashtable @{LogName='System'; Id=41; StartTime=$since} -ErrorAction SilentlyContinue).Count
"BugCheck 1001: " + @(Get-WinEvent -FilterHashtable @{LogName='System'; Id=1001; StartTime=$since} -ErrorAction SilentlyContinue).Count
"Clean boots (6005): " + @(Get-WinEvent -FilterHashtable @{LogName='System'; Id=6005; StartTime=$since} -ErrorAction SilentlyContinue).Count
