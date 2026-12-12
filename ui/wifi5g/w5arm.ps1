param([string]$Set = '', [switch]$Install, [switch]$Reboot)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
if ($Install) {
  $old = (pnputil /enum-drivers | Out-String) -split "`r?`n`r?`n" | ? { $_ -match 'nxpeach\.inf' } | % { if ($_ -match 'Published Name:\s+(oem\d+\.inf)') { $Matches[1] } }
  foreach ($o in $old) { "removing $o"; pnputil /delete-driver $o /force | Select-Object -Last 1 }
  pnputil /add-driver C:\peach-stage1\package5g2\nxpeach.inf /install | Select-Object -Last 2
}
foreach ($n in 'W5Sbs','W5DualMacCfg','W5InitFlags','W5InitVdevs','W5InitHostSvc','W5InitFlags2','W5InitBandToMac','W5Scan5gOnly','W5BdfElf','W5HdsBin','W5SoftSku','W5ChainMask5g') { Set-ItemProperty $k $n 0 -Type DWord }
foreach ($kv in ($Set -split ',' | ? { $_ })) { $a = $kv -split '='; Set-ItemProperty $k $a[0] ([int]$a[1]) -Type DWord }
Set-ItemProperty $k ImsiMode 11 -Type DWord
Set-ItemProperty $k BhiArm 1 -Type DWord
(Get-ItemProperty $k | Select W5* | fl | Out-String).Trim()
if ($Reboot) { shutdown /r /t 3 /c w5test; 'rebooting' }
