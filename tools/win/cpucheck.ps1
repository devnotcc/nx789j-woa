$ProgressPreference='SilentlyContinue'
function freq { (Get-Counter '\Processor Information(*)\Processor Frequency').CounterSamples | ? InstanceName -notlike '*total' | sort InstanceName | % { [int]$_.CookedValue } }
"freq: $((freq) -join ' ')"
function bench($mask) {
  [Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = [IntPtr]$mask
  Start-Sleep -Milliseconds 200
  $s=[Diagnostics.Stopwatch]::StartNew(); $x=0.0; for($i=1;$i -lt 3000000;$i++){ $x += [math]::Sqrt($i) }; $s.ElapsedMilliseconds
}
"core0 ms: $(bench 0x01)  core0 again: $(bench 0x01)"; "core6 ms: $(bench 0x40)  core6 again: $(bench 0x40)"
[Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = [IntPtr]0xFF
$jobs = 1..8 | % { Start-Job { $e=(Get-Date).AddSeconds(90); $x=0.0; while((Get-Date) -lt $e){ for($i=1;$i -lt 200000;$i++){$x+=[math]::Sqrt($i)} } } }
Start-Sleep 70; "under load freq: $((freq) -join ' ')"
$jobs | Wait-Job | Out-Null; $jobs | Remove-Job
"load done; core0 after: $(bench 0x01)"
"whea/kernel-power events: $((Get-WinEvent -FilterHashtable @{LogName='System'; ProviderName='Microsoft-Windows-WHEA-Logger','Microsoft-Windows-Kernel-Power'; StartTime=(Get-Date).AddMinutes(-10)} -EA SilentlyContinue | ? Id -in 1,18,19,41,47 | Measure-Object).Count)"
