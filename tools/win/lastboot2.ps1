Get-WinEvent -LogName 'Microsoft-Windows-Kernel-PnP/Configuration' -MaxEvents 400 | ? { $_.Message -match 'DEV_110E|PNP0A08' } | Select -First 8 | % { "{0} {1:HH:mm:ss} {2} " -f $_.RecordId,$_.TimeCreated,$_.Id + (($_.Message -replace '\s+',' ')) }
"--- USB/xHCI errors"
Get-WinEvent -LogName Microsoft-Windows-USB-USBXHCI-Operational -MaxEvents 2 | % { "{0:HH:mm:ss} {1}" -f $_.TimeCreated, (($_.Message -replace '\s+',' ').Substring(0,200)) }
Get-ChildItem C:\Windows\LiveKernelReports -Recurse -Filter *.dmp | Sort LastWriteTime | Select -Last 2 | % { "$($_.LastWriteTime) $($_.FullName)" }
"--- net events in that boot"
Get-WinEvent -LogName System -MaxEvents 900 | ? { $_.RecordId -ge 3391 -and $_.RecordId -le 3475 -and $_.ProviderName -match 'Dhcp|Time|NDIS|rndis' } | % { "{0:HH:mm:ss} {1}" -f $_.TimeCreated, $_.ProviderName } | Select -Last 3
Get-WinEvent -FilterHashtable @{LogName='Tailscale','Application'} -MaxEvents 0 -ErrorAction SilentlyContinue
