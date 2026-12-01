$d = Get-PnpDevice | ? { $_.InstanceId -like 'PCI*VEN_17CB*' } | Select -First 1
Get-PnpDeviceProperty -InstanceId $d.InstanceId | ? { $_.KeyName -match 'Problem|Location|Inf|Resource|Address|BusNumber|Service|Status' } | % { "$($_.KeyName) = $($_.Data -join ' ')" }
"--- kernel-pnp"
Get-WinEvent -LogName 'Microsoft-Windows-Kernel-PnP/Configuration' -MaxEvents 300 | ? { $_.Message -like '*VEN_17CB*' -or $_.Message -like '*PNP0A08*' } | Select -First 6 | % { "$($_.Id) " + ($_.Message -replace '\s+',' ') }
"--- other users of GSIV 181-184 / memory 0x40000000"
Get-CimInstance Win32_IRQResource | ? { $_.IRQNumber -ge 176 -and $_.IRQNumber -le 190 } | % { "irq $($_.IRQNumber) $($_.Name)" }
Get-CimInstance Win32_PnPAllocatedResource | % { if($_.Antecedent.CimClass.CimClassName -eq 'Win32_DeviceMemoryAddress' -and $_.Antecedent.StartingAddress -ge 0x3f000000 -and $_.Antecedent.StartingAddress -le 0x45000000){ "{0:x} {1}" -f $_.Antecedent.StartingAddress,$_.Dependent.DeviceID } elseif($_.Antecedent.CimClass.CimClassName -eq 'Win32_IRQResource' -and $_.Antecedent.IRQNumber -ge 176 -and $_.Antecedent.IRQNumber -le 190){ "irq $($_.Antecedent.IRQNumber) $($_.Dependent.DeviceID)" } }
