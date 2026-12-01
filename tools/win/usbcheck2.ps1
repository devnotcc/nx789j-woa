"--- newest system events (record order)"
Get-WinEvent -LogName System -MaxEvents 900 | ? { $_.Id -in 12,13,41,109,6008,219,50,7034,7031,4101,1074,10000,10001,20001,20003 -or $_.ProviderName -match 'USB|xHCI|BugCheck|WHEA|Ndis|usbrndis|rndis' } | Select -First 30 | % { $m=(($_.Message -replace '\s+',' ')+''); "{0} {1:HH:mm:ss} {2} {3} {4}" -f $_.RecordId,$_.TimeCreated,$_.ProviderName,$_.Id,$m.Substring(0,[Math]::Min(150,$m.Length)) }
"--- ESP logs"
mountvol S: /s
Get-ChildItem S:\EFI\nx -ErrorAction SilentlyContinue | % { "{0} {1} {2}" -f $_.LastWriteTime,$_.Length,$_.Name }
Get-Content S:\EFI\nx\UsbHost.log -Tail 25 -ErrorAction SilentlyContinue
mountvol S: /d
