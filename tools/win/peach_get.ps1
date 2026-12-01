# peach_get.ps1 <name> : collect tables/PnP/registry and the boot log into C:\peach-stage1\<name>
param([string]$Name)
Set-Location C:\peach-stage1
"uptime $([int]([Environment]::TickCount/1000))"
powershell -NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\Collect-Peach.ps1 -Output "C:\peach-stage1\$Name" | Out-Null
mountvol S: /s
Copy-Item S:\EFI\nx\usbhost.log "C:\peach-stage1\$Name\"
"flags left: pcie-once=$(Test-Path S:\EFI\nx\pcie-once) msi-once=$(Test-Path S:\EFI\nx\peach-msi-once)"
mountvol S: /d
"tables: $((Get-Content $Name\table-list.txt) -join ' ')"
Get-PnpDevice -PresentOnly | ? { $_.InstanceId -match 'DEV_110E|PNP0A08' } | % { "$($_.Status) $($_.Problem) $($_.InstanceId)" }
Get-PnpDevice -PresentOnly | ? { $_.Class -in 'USB','Net','DiskDrive' -and $_.Status -ne 'OK' } | % { "BAD $($_.Class) $($_.FriendlyName) $($_.Problem)" }
"net: " + ((Get-NetAdapter | ? Status -eq Up | % InterfaceDescription) -join '; ')
Get-Content "$Name\usbhost.log" | Select-String 'pcie|MCFG|peach|DSDT P|usbsts|usbfn' | % Line
