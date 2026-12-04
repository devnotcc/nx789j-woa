$a = Get-NetAdapter | Where-Object InterfaceDescription -eq 'NX789J Wi-Fi'
if ($a.Name -ne 'NX Wi-Fi') { Rename-NetAdapter -Name $a.Name -NewName 'NX Wi-Fi' }
Set-NetIPInterface -InterfaceAlias 'NX Wi-Fi' -AutomaticMetric Disabled -InterfaceMetric 500
Get-NetIPInterface -InterfaceAlias 'NX Wi-Fi' | Format-Table InterfaceAlias,AddressFamily,InterfaceMetric,Dhcp,ConnectionState -AutoSize | Out-String
