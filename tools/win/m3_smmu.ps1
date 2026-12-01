# m3_smmu.ps1 : nxpeach mode 3 (no BHI), install new boot app, arm pcie-once + peach-v2m-once + smmu-once, reboot
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
Set-ItemProperty $k ImsiMode 3 -Type DWord
Set-ItemProperty $k BhiArm 0 -Type DWord
Get-ItemProperty $k | Select-Object ImsiMode, BhiArm | Format-List | Out-String
& C:\peach-stage1\v2m_boot.ps1 -Smmu
