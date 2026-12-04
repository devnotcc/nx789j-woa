# nousb.ps1: cable-free check. Disables the USB RNDIS adapter for ~90 s so "NX Wi-Fi" is the only route, runs
# unbound DNS/HTTP/download tests, re-enables USB. Output C:\peach-stage1\nousb.txt (no addresses). Run via nousb_start.ps1.
$o = 'C:\peach-stage1\nousb.txt'
function W($m) { "{0:HH:mm:ss} $m" -f (Get-Date) | Add-Content $o }
$usb = Get-NetAdapter | Where-Object { $_.InterfaceDescription -match 'Remote NDIS|RNDIS' -and $_.Status -eq 'Up' } | Select-Object -First 1
if (!$usb) { W 'no USB adapter found'; exit }
W "usb adapter: $($usb.Name)"
try {
  Disable-NetAdapter -Name $usb.Name -Confirm:$false
  Start-Sleep 15
  $r = Get-NetRoute -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Where-Object { $_.State -ne 'Unreachable' }
  W ("default routes: " + (($r | ForEach-Object { $_.InterfaceAlias }) -join ', '))
  $d = Resolve-DnsName -Name www.microsoft.com -Type A -ErrorAction SilentlyContinue
  W ("dns: " + [bool]$d)
  try { $w = Invoke-WebRequest -UseBasicParsing -TimeoutSec 20 http://www.msftconnecttest.com/connecttest.txt; W "http: $($w.StatusCode) '$($w.Content)'" } catch { W "http: FAIL $($_.Exception.Message)" }
  $c = & curl.exe -sL -o NUL -w "%{http_code} %{speed_download}" --max-time 40 https://proof.ovh.net/files/10Mb.dat
  W "download 10MB (unbound): $c"
  $p = & ping.exe -n 10 1.1.1.1; W ("ping: " + (($p | Select-String 'Lost|Average') -join ' | '))
  $n = (Get-NetConnectionProfile -ErrorAction SilentlyContinue | ForEach-Object { "$($_.InterfaceAlias)=$($_.IPv4Connectivity)" }) -join ', '
  W "connectivity: $n"
} finally {
  Enable-NetAdapter -Name $usb.Name -Confirm:$false
  W 'usb re-enabled'
  'DONE' | Add-Content $o
}
