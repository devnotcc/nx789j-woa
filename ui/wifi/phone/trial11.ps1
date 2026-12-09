# trial11.ps1: install nxpeach 0.21 (package21), add the WLAN profile, arm ONE mode-11 boot (+ nxwifi once) and the guard.
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
$old = (pnputil /enum-drivers | Out-String) -split "`r?`n`r?`n" | Where-Object { $_ -match 'nxpeach\.inf' } |
  ForEach-Object { if ($_ -match 'Published Name:\s+(oem\d+\.inf)') { $Matches[1] } }
foreach ($o in $old) { "removing $o"; pnputil /delete-driver $o /uninstall /force | Select-Object -Last 1 }
pnputil /add-driver C:\peach-stage1\package21\nxpeach.inf /install | Select-Object -Last 2
& C:\peach-stage1\wlanprofile.ps1
if ((Get-FileHash C:\peach-stage1\fw\amss20.bin).Hash -ne '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85') { 'firmware mismatch'; exit 1 }
Set-ItemProperty $k ImsiMode 11 -Type DWord
Set-ItemProperty $k WlanArm 1 -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxwifi\Parameters Arm 1 -Type DWord
& C:\peach-stage1\v2m_boot.ps1 -NoReboot | Out-Null
if (Test-Path C:\peach-stage1\adsp.enabled) { mountvol S: /s | Out-Null; Set-Content -LiteralPath S:\EFI\nx\adsp-once -Value 1 -Encoding ascii; mountvol S: /d | Out-Null }
Set-Content C:\peach-stage1\wlan11.test 1
mountvol S: /s | Out-Null; "ESP: " + ((Get-ChildItem S:\EFI\nx -Filter *once* | ForEach-Object Name) -join ' '); mountvol S: /d | Out-Null
(Get-PnpDevice | Where-Object InstanceId -like 'PCI\VEN_17CB&DEV_110E*' | Get-PnpDeviceProperty DEVPKEY_Device_DriverVersion).Data
