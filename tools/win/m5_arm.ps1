# m5_arm.ps1 : set nxpeach mode 5 (BHI + MHI) parameters, show them, then run v2m_boot.ps1 (arms pcie-once + peach-v2m-once, reboots)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
$fw = 'C:\peach-stage1\fw\amss20.bin'
if ((Get-FileHash $fw).Hash -ne '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85' -or (Get-Item $fw).Length -ne 6869056) { 'firmware mismatch'; exit 1 }
Set-ItemProperty $k BhiFirmwarePath $fw -Type String
Set-ItemProperty $k ImsiMode 5 -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
Set-ItemProperty $k SmmuShare 1 -Type DWord
Get-ItemProperty $k | Select-Object ImsiMode, BhiArm, SmmuShare, LineGsiv, BhiFirmwarePath | Format-List | Out-String
& C:\peach-stage1\v2m_boot.ps1
