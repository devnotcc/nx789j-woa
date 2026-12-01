# heartbeat after boot: Wi-Fi device, USB, network; 6 minutes
$log = 'C:\Users\nx\nxhb.log'
"=== boot, uptime $([int]([Environment]::TickCount/1000))" | Out-File $log -Append
for ($i=0; $i -lt 36; $i++) {
  $w = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | ? InstanceId -like 'PCI\VEN_17CB&DEV_110E*'
  $u = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | ? { $_.Class -eq 'Net' -and $_.FriendlyName -like '*NDIS*' }
  $x = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | ? FriendlyName -like '*eXtensible Host*'
  $ip = (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | ? { $_.InterfaceAlias -notmatch 'Loopback|Tailscale' -and $_.IPAddress -notlike '169.254*' } | % IPAddress) -join ','
  "up=$([int]([Environment]::TickCount/1000)) wifi=$($w.Status)/$($w.Problem) xhci=$($x.Status) rndis=$($u.Status) ip=$ip" | Out-File $log -Append
  Start-Sleep 10
}
