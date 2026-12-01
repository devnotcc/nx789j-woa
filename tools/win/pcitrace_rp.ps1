# pcitrace.ps1 : trace Microsoft-Windows-PCI (+Kernel-PnP) around a restart of the Peach device, dump events
$ErrorActionPreference = 'Continue'
$i = (Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'PCI\VEN_17CB&DEV_011C*').InstanceId
$etl = 'C:\peach-stage1\pci.etl'
Remove-Item $etl -ErrorAction SilentlyContinue
logman stop nxpci -ets 2>$null | Out-Null
logman start nxpci -p '{1A9443D4-B099-44D6-8EB1-829B9C2FE290}' 0xffffffffffffffff 0xff -o $etl -ets | Out-Null
logman update nxpci -p 'Microsoft-Windows-Kernel-PnP' 0xffffffffffffffff 0xff -ets | Out-Null
pnputil /restart-device $i | Select-Object -Last 2
Start-Sleep 3
logman stop nxpci -ets | Out-Null
$ev = Get-WinEvent -Path $etl -Oldest -ErrorAction SilentlyContinue
"events: $($ev.Count)"
$ev | Where-Object { $_.ProviderName -eq 'Microsoft-Windows-PCI' -or $_.Message -match '17CB' } |
  ForEach-Object { '{0} {1} {2} | {3}' -f $_.TimeCreated.ToString('HH:mm:ss.fff'), $_.ProviderName, $_.Id, (($_.Message -replace '\s+', ' ')) }
'--- PCI event field dump (no message text)'
$ev | Where-Object ProviderName -eq 'Microsoft-Windows-PCI' | ForEach-Object {
  '{0} id={1} task={2} op={3} props={4}' -f $_.TimeCreated.ToString('HH:mm:ss.fff'), $_.Id, $_.TaskDisplayName, $_.OpcodeDisplayName, (($_.Properties | ForEach-Object { $_.Value }) -join ',')
}
