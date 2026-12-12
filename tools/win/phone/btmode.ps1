param([int]$Mode = 2, [int]$Wait = 12)
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
Set-ItemProperty $p Mode $Mode -Type DWord
C:\peach-stage1\nxwlan\devcon.exe restart root\nxbt | Out-Null
Start-Sleep $Wait
Get-ItemProperty $p | Select-Object * -ExcludeProperty PS* | Format-List | Out-String -Width 200
Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match 'NXBT|BTHMINI|ROOT\SYSTEM' -or $_.Class -eq 'Bluetooth' } | Format-Table Status,Class,FriendlyName,InstanceId -AutoSize | Out-String -Width 200
