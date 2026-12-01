$ev = Get-WinEvent -LogName System -MaxEvents 900
"--- event 41 data"
$e = $ev | ? { $_.Id -eq 41 -and $_.ProviderName -match 'Kernel-Power' } | Select -First 1
$x=[xml]$e.ToXml(); ($x.Event.EventData.Data | ? { $_.Name -match 'Bugcheck|PowerButton|SleepInProgress|LongPower' } | % { "$($_.Name)=$($_.'#text')" }) -join ' '
"--- events of the boot before this one (records 3391..3475)"
$ev | ? { $_.RecordId -ge 3391 -and $_.RecordId -le 3475 -and $_.Id -ne 55 } | Sort RecordId | % { $m=(($_.Message -replace '\s+',' ')+''); "{0} {1:HH:mm:ss} {2} {3} {4}" -f $_.RecordId,$_.TimeCreated,($_.ProviderName -replace 'Microsoft-Windows-',''),$_.Id,$m.Substring(0,[Math]::Min(110,$m.Length)) }
"--- setupapi"
$l = Get-Content C:\Windows\INF\setupapi.dev.log -Tail 600
$i = $l | Select-String -SimpleMatch 'DEV_110E' | Select -Last 6
$i | % { "$($_.LineNumber): $($_.Line)" }
"--- crash settings"
Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl | Select CrashDumpEnabled,AutoReboot,DumpFile | Format-List | Out-String
