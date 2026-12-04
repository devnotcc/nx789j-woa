$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters'
New-Item -Path $p -Force | Out-Null
Set-ItemProperty $p Arm 1 -Type DWord
cd C:\peach-stage1\nxbatt
$have = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'root\nxbatt' }
if ($have) { C:\peach-stage1\nxwlan\devcon.exe update nxbatt.inf root\nxbatt } else { C:\peach-stage1\nxwlan\devcon.exe install nxbatt.inf root\nxbatt }
Start-Sleep 15
Get-ItemProperty $p | Select-Object * -ExcludeProperty PS* | Format-List | Out-String
