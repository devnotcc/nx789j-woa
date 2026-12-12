param([int]$Mode = 1, [int]$Baud = 0)
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
if (!(Test-Path $p)) { New-Item -Path $p -Force | Out-Null }
Set-ItemProperty $p Mode $Mode -Type DWord
Set-ItemProperty $p StartDelayMs 3000 -Type DWord
Set-ItemProperty $p Baud $Baud -Type DWord
cd C:\peach-stage1\nxbt
$have = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'root\nxbt' }
if ($have) { C:\peach-stage1\nxwlan\devcon.exe update nxbt.inf root\nxbt } else { C:\peach-stage1\nxwlan\devcon.exe install nxbt.inf root\nxbt }
Start-Sleep 12
Get-ItemProperty $p | Select-Object * -ExcludeProperty PS* | Format-List | Out-String -Width 200
