# m9_arm.ps1 [-Tme53 0] [-Qdss 0] [-Cal 0] [-ReadyMs 20000] (+ m8 options) : nxpeach mode 6 round 9 (TME-L / FW_READY), archive old rddm.bin, reboot via v2m_boot.ps1
param([int]$Events = 0, [int]$SkipIpcr = 0, [int]$Misc = 0, [int]$MemMax = 0xafffffff, [int]$Align = 0x10000, [int]$Delayed = 0, [int]$Tme53 = 0, [int]$Qdss = 0, [int]$Cal = 0, [int]$ReadyMs = 20000)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
$fw = 'C:\peach-stage1\fw\amss20.bin'
if ((Get-FileHash $fw).Hash -ne '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85') { 'firmware mismatch'; exit 1 }
if (Test-Path C:\peach-stage1\rddm.bin) { Move-Item C:\peach-stage1\rddm.bin ("C:\peach-stage1\rddm-{0:yyyyMMdd-HHmmss}.bin" -f (Get-Date)) }
Set-ItemProperty $k BhiFirmwarePath $fw -Type String
Set-ItemProperty $k SmmuShare 1 -Type DWord
Set-ItemProperty $k ImsiMode 6 -Type DWord
Set-ItemProperty $k MhiRddm 1 -Type DWord
Set-ItemProperty $k MhiStockEvents $Events -Type DWord
Set-ItemProperty $k MhiSkipIpcr $SkipIpcr -Type DWord
Set-ItemProperty $k MhiReadMisc $Misc -Type DWord
Set-ItemProperty $k QmiMemMax $MemMax -Type DWord
Set-ItemProperty $k QmiMemAlign $Align -Type DWord
Set-ItemProperty $k QmiForceDelayed $Delayed -Type DWord
Set-ItemProperty $k QmiTmeContinue53 $Tme53 -Type DWord
Set-ItemProperty $k QmiQdssConfig $Qdss -Type DWord
Set-ItemProperty $k QmiCalIndications $Cal -Type DWord
Set-ItemProperty $k QmiReadyWaitMs $ReadyMs -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
Get-ItemProperty $k | Select-Object ImsiMode, BhiArm, SmmuShare, MhiRddm, MhiStockEvents, MhiSkipIpcr, QmiMemMax, QmiMemAlign, QmiTmeContinue53, QmiQdssConfig, QmiCalIndications, QmiReadyWaitMs | Format-List | Out-String
& C:\peach-stage1\v2m_boot.ps1
