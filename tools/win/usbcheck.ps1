"now $(Get-Date)  uptime_s $([Environment]::TickCount/1000)"
"--- USBXHCI operational"
Get-WinEvent -LogName Microsoft-Windows-USB-USBXHCI-Operational -MaxEvents 8 | % { "{0:MM-dd HH:mm:ss} id={1} {2}" -f $_.TimeCreated,$_.Id,(($_.Message -replace '\s+',' ')+'') }
"--- WER / livekernel"
Get-WinEvent -FilterHashtable @{LogName='Application'; ProviderName='Windows Error Reporting'; StartTime=(Get-Date).AddHours(-3)} -ErrorAction SilentlyContinue | ? { $_.Message -match 'LiveKernel|BlueScreen' } | Select -First 4 | % { $m=($_.Message -replace '\s+',' '); "{0:HH:mm:ss} {1}" -f $_.TimeCreated,$m.Substring(0,[Math]::Min(330,$m.Length)) }
"--- devices"
Get-PnpDevice -PresentOnly | ? { $_.Class -in 'USB','Net' -or $_.Status -ne 'OK' } | % { "{0} {1} [{2}] {3}" -f $_.Status,$_.Problem,$_.Class,$_.FriendlyName }
"--- dumps"
Get-ChildItem C:\Windows\LiveKernelReports,C:\Windows\Minidump -Recurse -File -ErrorAction SilentlyContinue | Sort LastWriteTime | Select -Last 3 | % { "$($_.LastWriteTime) $($_.FullName)" }
