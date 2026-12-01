$d = Get-PnpDevice -PresentOnly | ? InstanceId -like 'PCI\VEN_17CB&DEV_110E*'
$k = "HKLM:\SYSTEM\CurrentControlSet\Enum\$($d.InstanceId)\Device Parameters\Interrupt Management\MessageSignaledInterruptProperties"
"before MSISupported=$((Get-ItemProperty $k).MSISupported)"
Set-ItemProperty $k -Name MSISupported -Value 0
"after MSISupported=$((Get-ItemProperty $k).MSISupported)"
Disable-PnpDevice -InstanceId $d.InstanceId -Confirm:$false
Start-Sleep 2
Enable-PnpDevice -InstanceId $d.InstanceId -Confirm:$false
Start-Sleep 6
reg query HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
Get-PnpDevice -PresentOnly | ? InstanceId -like '*DEV_110E*' | % { "$($_.Status) $($_.Problem)" }
"uptime $([int]([Environment]::TickCount/1000))"
