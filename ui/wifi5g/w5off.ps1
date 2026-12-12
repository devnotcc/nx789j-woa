$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
foreach ($n in 'W5Sbs','W5DualMacCfg','W5InitFlags','W5InitVdevs','W5InitHostSvc','W5InitFlags2','W5InitBandToMac','W5Scan5gOnly','W5BdfElf','W5HdsBin','W5SoftSku','W5ChainMask5g') { Set-ItemProperty $k $n 0 -Type DWord }
Get-ItemProperty $k | Select ImsiMode, BhiArm, W5Sbs, W5DualMacCfg, W5InitFlags | fl | Out-String
'uptime ' + [int]([Environment]::TickCount/1000)
Get-PnpDevice | ? { $_.InstanceId -like 'PCI*' -or $_.FriendlyName -match 'ADSP|aDSP|nxbatt|Battery|UCSI|nxucm|Peach|Wi-Fi|nxwifi' } | % { '{0,-8} {1,-45} {2}' -f $_.Status, $_.FriendlyName, $_.InstanceId }
'--- events since boot'
Get-WinEvent -FilterHashtable @{LogName='System'; StartTime=(Get-Date).AddMinutes(-15)} -ErrorAction SilentlyContinue | ? { $_.LevelDisplayName -match 'Error|Critical|Warning' } | Select -First 12 | % { "$($_.TimeCreated.ToString('HH:mm:ss')) $($_.ProviderName) $($_.Id) " + (($_.Message -replace '\s+',' ') + '').Substring(0, [Math]::Min(150, (($_.Message -replace '\s+',' ') + '').Length)) }
(Get-ItemProperty $k).ImsiPhase
(Get-ItemProperty $k).Phase
