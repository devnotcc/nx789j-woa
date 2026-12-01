"uptime $([int]([Environment]::TickCount/1000)) now $(Get-Date -Format HH:mm:ss)"
"--- driver report"; reg query HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
"--- device"; Get-PnpDevice | ? InstanceId -like '*DEV_110E*' | % { "present=$($_.Present) $($_.Status) $($_.Problem)" }
mountvol S: /s
"flags pcie-once=$(Test-Path S:\EFI\nx\pcie-once) msi-once=$(Test-Path S:\EFI\nx\peach-msi-once) persistent=$(Test-Path S:\EFI\nx\pcie)"
mountvol S: /d
"--- events"; Get-WinEvent -LogName System -MaxEvents 700 | ? { $_.Id -in 41,1001,6008,20001,20003,7045,7000,7026 } | Select -First 10 | % { "$($_.TimeCreated.ToString('HH:mm:ss')) $($_.Id) " + ($_.Message -replace '\s+',' ').Substring(0,[Math]::Min(170,($_.Message -replace '\s+',' ').Length)) }
"--- dumps"; Get-ChildItem C:\Windows\Minidump, C:\Windows\MEMORY.DMP -ErrorAction SilentlyContinue | % { "$($_.FullName) $($_.LastWriteTime) $($_.Length)" }
"--- setupapi"; Select-String -Path C:\Windows\INF\setupapi.dev.log -Pattern 'nxpeach|DEV_110E' -Context 0,1 | Select -Last 12 | % { $_.Line; $_.Context.PostContext }
