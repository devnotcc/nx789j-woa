# peach_reinstall.ps1 [-LineGsiv N] [-Mode N] : replace the installed nxpeach package with C:\peach-stage1\package03, report
param([int]$LineGsiv = 0, [int]$Mode = 0)
$ErrorActionPreference = 'Continue'
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
if (!(Test-Path $k)) { New-Item -Path $k -Force | Out-Null }
Set-ItemProperty -Path $k -Name ImsiMode -Value $Mode -Type DWord
Set-ItemProperty -Path $k -Name LineGsiv -Value $LineGsiv -Type DWord
"ImsiMode=$Mode LineGsiv=$LineGsiv"
$old = (pnputil /enum-drivers | Out-String) -split "`r?`n`r?`n" | Where-Object { $_ -match 'nxpeach\.inf' } |
  ForEach-Object { if ($_ -match 'Published Name:\s+(oem\d+\.inf)') { $Matches[1] } }
foreach ($o in $old) { "removing $o"; pnputil /delete-driver $o /uninstall /force | Select-Object -Last 1 }
pnputil /add-driver C:\peach-stage1\package03\nxpeach.inf /install | Select-Object -Last 4
Start-Sleep 5
$i = (Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'PCI\VEN_17CB&DEV_110E*').InstanceId
$p = Get-PnpDeviceProperty -InstanceId $i -KeyName DEVPKEY_Device_ProblemCode, DEVPKEY_Device_ProblemStatus, DEVPKEY_Device_DriverVersion
"{0} problem={1} pstatus=0x{2:X8} ver={3}" -f $i, $p[0].Data, $p[1].Data, $p[2].Data
Get-ItemProperty $k | Select-Object * -ExcludeProperty PS* | Format-List | Out-String -Width 200
