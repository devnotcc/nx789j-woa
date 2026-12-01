# m4_report.ps1 : nxpeach BHI report + ESP flags + crash evidence
$p = Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
foreach ($n in 'BhiBefore','BhiArmed','BhiAfter','BhiStopped') { "$n " + (($p.$n | ForEach-Object { '{0:x}' -f $_ }) -join ' ') }
$p | Select-Object Phase,ReportTime,IsrCount,IsrAckCount,LastIsrStatus,LastIsrReadback,Dbi86c,BhiPhase,BhiReportTime,BhiResult,BhiArm,BhiArmFlushStatus | Format-List | Out-String
"uptime " + [int]([Environment]::TickCount/1000)
Get-PnpDevice -InstanceId 'PCI\VEN_17CB*' | Select-Object Status,Problem,InstanceId | Format-Table -AutoSize | Out-String -Width 200
mountvol S: /s
try { Get-ChildItem S:\EFI\nx | Select-Object Name,Length,LastWriteTime | Format-Table | Out-String; Get-Content S:\EFI\nx\usbhost.log -Tail 12 } finally { mountvol S: /d }
Get-ChildItem C:\Windows\Minidump -ErrorAction SilentlyContinue | Select-Object Name,LastWriteTime | Format-Table | Out-String
Get-WinEvent -FilterHashtable @{LogName='System';Id=41,6008,1001,6005,6006} -MaxEvents 10 | Select-Object TimeCreated,Id | Format-Table | Out-String
