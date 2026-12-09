"--- services"; Get-Service WlanSvc | ForEach-Object { "WlanSvc $($_.Status) $($_.StartType)" }
"--- adapters"; Get-NetAdapter | Format-Table Name, InterfaceDescription, Status, MediaType, LinkSpeed -AutoSize | Out-String -Width 200
"--- nxwifi"; Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxwifi\Parameters -ErrorAction SilentlyContinue | Select-Object Arm, Phase, LastError, PeachBound, CmdCount, LastCmd, ScanCount, ConnectCount, ConnectResult, KeyCount, DisconnectCount | Format-List | Out-String
"--- nxpeach"; Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters | Select-Object EffectiveImsiMode, WlanArm, WlanMode, WlanPhase, WlanStatus, WlanBound, WlanScans, WlanBssFound, WlanConnects, WlanConnectStatus, WlanKeysInstalled, WlanRxEapol, WlanTxOk, WlanRxData, WlanRssi | Format-List | Out-String
"--- netsh"; (netsh wlan show interfaces) -match '^\s*(Name|Description|State|Radio type|Authentication|Receive rate|Signal)\s*:' 
(netsh wlan show networks) -match 'There are|SSID \d' | ForEach-Object { $_ -replace '(SSID \d+) : .*', '$1 : <masked>' }
"--- pnp"; Get-PnpDevice | Where-Object { $_.HardwareID -contains 'root\nxwifi' -or $_.InstanceId -like 'PCI\VEN_17CB*' } | Format-Table Status, Class, FriendlyName, InstanceId -AutoSize | Out-String -Width 200
"--- guard"; Get-Content C:\peach-stage1\wlanguard.log -Tail 3 -ErrorAction SilentlyContinue
