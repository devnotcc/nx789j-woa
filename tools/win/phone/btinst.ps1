# Mode 3 = Bluetooth on (1 = only look at the hardware, 2 = UART test), Baud 17 = 3.2 Mbaud. See also radio_install.ps1
param([int]$Mode = 3, [int]$Baud = 17)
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
