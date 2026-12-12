# Run on the phone as SYSTEM (or elevated). Installs nxusbq 0.2 as UPPER FILTER of the UFX function device.
# Takes effect at the next reboot (never pnputil /restart-device USB devices).
#   nxusbq-install.ps1            install, Enable=1, only DisableU2Susphy=1
#   nxusbq-install.ps1 -Remove    remove the filter (keeps the service, harmless when unreferenced)
# Rollback if the USB link breaks: ssh over Wi-Fi (nx / nxts), run with -Remove, reboot.
param([switch]$Remove, [int]$Enable = 1)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$dev = Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'URS\VEN_QCOM&DEV_0C8B&FUNCTION\*' | Select-Object -First 1
if (-not $dev) { throw 'UFX function device not found' }
$ek = "HKLM:\SYSTEM\CurrentControlSet\Enum\$($dev.InstanceId)"
$cur = @((Get-ItemProperty $ek -Name UpperFilters -ErrorAction SilentlyContinue).UpperFilters | Where-Object { $_ })
$rest = @($cur | Where-Object { $_ -ne 'nxusbq' })
if ($Remove) {
    if ($rest.Count) { Set-ItemProperty $ek -Name UpperFilters -Value ([string[]]$rest) -Type MultiString }
    else { Remove-ItemProperty $ek -Name UpperFilters -ErrorAction SilentlyContinue }
    "removed from $($dev.InstanceId); reboot to apply"; return
}
Copy-Item "$here\nxusbq.sys" "$env:SystemRoot\System32\drivers\nxusbq.sys" -Force
$sk = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxusbq'
New-Item $sk -Force | Out-Null
New-ItemProperty $sk -Name Type -Value 1 -PropertyType DWord -Force | Out-Null
New-ItemProperty $sk -Name Start -Value 3 -PropertyType DWord -Force | Out-Null
New-ItemProperty $sk -Name ErrorControl -Value 1 -PropertyType DWord -Force | Out-Null
New-ItemProperty $sk -Name ImagePath -Value '\SystemRoot\System32\drivers\nxusbq.sys' -PropertyType ExpandString -Force | Out-Null
New-Item "$sk\Parameters\Wdf" -Force | Out-Null
New-ItemProperty "$sk\Parameters\Wdf" -Name KmdfLibraryVersion -Value '1.33' -PropertyType String -Force | Out-Null
New-ItemProperty "$sk\Parameters" -Name Enable -Value $Enable -PropertyType DWord -Force | Out-Null
New-ItemProperty "$sk\Parameters" -Name DisableU2Susphy -Value 1 -PropertyType DWord -Force | Out-Null
New-ItemProperty "$sk\Parameters" -Name DisableClkGating -Value 0 -PropertyType DWord -Force | Out-Null
Set-ItemProperty $ek -Name UpperFilters -Value ([string[]]($rest + 'nxusbq')) -Type MultiString
"installed on $($dev.InstanceId) (Enable=$Enable); reboot to apply. Readback: $sk\Parameters (Phase 2 = mapped, Applies, WritesSusphy, LastGusb2PhyCfg)"
