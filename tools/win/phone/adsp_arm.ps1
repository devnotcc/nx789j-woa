# adsp_arm.ps1: install UsbHostPeachAdsp.efi via v2m_boot (Wi-Fi mode 10 armed) + ESP adsp-once. No reboot.
if (!(Test-Path C:\peach-stage1\UsbHostPeachV2m.noadsp.efi)) { 'no backup, abort'; exit 1 }
Copy-Item C:\peach-stage1\UsbHostPeachAdsp.efi C:\peach-stage1\UsbHostPeachV2m.efi -Force
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
Set-ItemProperty $k ImsiMode 10 -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
& C:\peach-stage1\v2m_boot.ps1 -NoReboot | Out-Null
mountvol S: /s
Set-Content -LiteralPath S:\EFI\nx\adsp-once -Value 1 -Encoding ascii
# persistent Wi-Fi flags while ADSP experiments may hang a boot (remove when done)
Set-Content -LiteralPath S:\EFI\nx\pcie -Value 1 -Encoding ascii
Set-Content -LiteralPath S:\EFI\nx\peach-v2m -Value 1 -Encoding ascii
Get-ChildItem S:\EFI\nx | ForEach-Object Name
'esp ' + (Get-FileHash S:\EFI\nx\UsbHost.efi).Hash.Substring(0, 16)
mountvol S: /d
