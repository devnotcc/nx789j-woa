# Start nxpeach with no interrupts (MSISupported=0, the chip has no line interrupt) to test register access alone.
$d = Get-PnpDevice -PresentOnly | ? InstanceId -like 'PCI\VEN_17CB&DEV_110E*'
$k = "HKLM:\SYSTEM\CurrentControlSet\Enum\$($d.InstanceId)\Device Parameters\Interrupt Management\MessageSignaledInterruptProperties"
Set-ItemProperty $k -Name MSISupported -Value 0
"MSISupported=$((Get-ItemProperty $k).MSISupported)"
pnputil /restart-device "$($d.InstanceId)"
Start-Sleep 6
reg query HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
Get-PnpDevice -PresentOnly | ? InstanceId -like '*DEV_110E*' | % { "$($_.Status) $($_.Problem)" }
"uptime $([int]([Environment]::TickCount/1000))"
