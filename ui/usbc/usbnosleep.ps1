# USB power saving off: plugging something in does not wake the sleeping controller on this phone. -Undo puts it back.
# Run it as administrator, best with a hub plugged in (it also covers the devices that are present).
param([switch]$Undo)
$v=if($Undo){1}else{0}
foreach($m in 'setacvalueindex','setdcvalueindex'){ powercfg /$m SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 $v }
powercfg /setactive SCHEME_CURRENT
Get-CimInstance -Namespace root\wmi -ClassName MSPower_DeviceEnable -ea 0 | ? { $_.InstanceName -match '^(ACPI\\QCOM0C8B|URS\\|USB\\)' } | % { $_ | Set-CimInstance -Property @{Enable=[bool]$Undo} -ea 0 }
Get-CimInstance -Namespace root\wmi -ClassName MSPower_DeviceEnable -ea 0 | ? { $_.InstanceName -match '^(ACPI\\QCOM0C8B|URS\\|USB\\)' } | % { "$($_.InstanceName) may sleep: $($_.Enable)" }
powercfg /q SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 | sls 'Current'
