$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
$i = (Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'PCI\VEN_17CB&DEV_110E*').InstanceId
'ver=' + (Get-PnpDeviceProperty -InstanceId $i -KeyName DEVPKEY_Device_DriverVersion).Data + ' status=' + (Get-PnpDevice -InstanceId $i).Status
$q = Get-ItemProperty $k
foreach ($n in 'W5ChainMask5gSent','W5ChainMask5gStatus','W5EffectiveBdfElf','W5SoftSkuStatus','W5BandToMacSent','W5BandToMacCount','W5BandToMacHwMode','W5HwModeRespSeen','W5HwModeRespPdev','W5HwModeRespStatus','W5HwModeRespMode','W5DualMacRespSeen','W5DualMacRespStatus','WmiPhase','ScanPhase','W5InitFlagsSent','W5InitHostSvcFlags','W5InitFlags2','W5FeatureSetSent','W5FeatureSetStatus','W5SbsSent','W5SbsHwMode','W5SbsStatus','W5DualMacCfgSent','W5DualMacCfgStatus','ScanHwMode','ScanHwStatus','W5Scan5gFrames','ScanMgmtSeen','ScanBssCount','ScanBssByBand','ScanFramesByBand') { if ($null -ne $q.$n) { "$n=" + $(if ($q.$n -is [int] -or $q.$n -is [long]) { '0x{0:X}' -f $q.$n } else { $q.$n }) } }
$b = $q.W5Scan5gChanRx
if ($b) { for ($j = 0; $j -lt $b.Length; $j += 8) { $f = [BitConverter]::ToUInt32($b, $j); $c = [BitConverter]::ToUInt32($b, $j + 4); if ($c) { "  $f MHz: $c" } } }
$nets = netsh wlan show networks mode=bssid | Select-String 'Band|Channel' | % { ($_ -split ':', 2)[1].Trim() }
'netsh band/channel counts: ' + (($nets | Group-Object | % { "$($_.Name)x$($_.Count)" }) -join ' ')
(Get-NetAdapter -Name Wi-Fi -ErrorAction SilentlyContinue).Status
$ps = Add-Type -MemberDefinition '[DllImport("kernel32.dll")] public static extern bool GetSystemPowerStatus(byte[] s);' -Name P5 -Namespace W5 -PassThru
$s = New-Object byte[] 12; [void]$ps::GetSystemPowerStatus($s); 'Power: ACLine={0} Flag={1} Pct={2} nxbatt={3}' -f $s[0], $s[1], $s[2], (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters).Phase
