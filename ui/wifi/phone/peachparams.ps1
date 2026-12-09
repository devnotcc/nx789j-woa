# peachparams.ps1 -Mode N [-WlanArm N]: (re)write the nxpeach Parameters a pnputil uninstall wipes (values from m10_arm.ps1 +
# linkrun.sh) and arm the next boot's Peach handoff (BhiArm + ESP pcie-once/peach-v2m-once + adsp-once). No reboot.
param([int]$Mode = 10, [int]$WlanArm = 0)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
if (!(Test-Path $k)) { New-Item -Path $k -Force | Out-Null }
$fw = 'C:\peach-stage1\fw\amss20.bin'
if ((Get-FileHash $fw).Hash -ne '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85') { 'firmware mismatch'; exit 1 }
Set-ItemProperty $k BhiFirmwarePath $fw -Type String
$d = @{ SmmuShare=1; MhiRddm=1; MhiStockEvents=0; MhiSkipIpcr=0; MhiReadMisc=0; QmiMemMax=0xafffffff; QmiMemAlign=0x10000;
        QmiForceDelayed=0; QmiTmeContinue53=1; QmiQdssConfig=1; QmiCalIndications=1; QmiReadyWaitMs=60000; LineGsiv=0; HttMgmtMirror=0 }
foreach ($n in $d.Keys) { Set-ItemProperty $k $n ([int]$d[$n]) -Type DWord }
Set-ItemProperty $k ImsiMode $Mode -Type DWord
Set-ItemProperty $k WlanArm $WlanArm -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
& C:\peach-stage1\v2m_boot.ps1 -NoReboot | Out-Null
if (Test-Path C:\peach-stage1\adsp.enabled) { mountvol S: /s | Out-Null; Set-Content -LiteralPath S:\EFI\nx\adsp-once -Value 1 -Encoding ascii; mountvol S: /d | Out-Null }
mountvol S: /s | Out-Null; "ESP: " + ((Get-ChildItem S:\EFI\nx -Filter *once* | ForEach-Object Name) -join ' '); mountvol S: /d | Out-Null
Get-ItemProperty $k | Select-Object ImsiMode, WlanArm, BhiArm, SmmuShare, LineGsiv, QmiMemMax | Format-List | Out-String
