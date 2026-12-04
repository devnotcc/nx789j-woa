$ip = (Get-NetIPAddress -InterfaceAlias 'NX Wi-Fi' -AddressFamily IPv4 -ErrorAction SilentlyContinue | Select-Object -First 1).IPAddress
if (-not $ip) { 'no ipv4'; exit }
$gw = (Get-NetRoute -InterfaceAlias 'NX Wi-Fi' -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Select-Object -First 1).NextHop
$p = & ping.exe -n 5 -S $ip $gw; "gateway ping: " + (($p | Select-String 'Lost|Average') -join ' | ')
$p = & ping.exe -n 5 -S $ip 1.1.1.1; "1.1.1.1 ping: " + (($p | Select-String 'Lost|Average') -join ' | ')
$r = & curl.exe -s -o NUL -w "http=%{http_code} time=%{time_total}s size=%{size_download}" --interface $ip --max-time 20 http://www.msftconnecttest.com/connecttest.txt; "http: $r"
$r = & curl.exe -s -o NUL -w "https=%{http_code} time=%{time_total}s speed=%{speed_download}B/s" --interface $ip --max-time 30 https://speed.cloudflare.com/__down?bytes=5000000; "dl5MB: $r"
$d = Resolve-DnsName -Name example.com -Server $gw -Type A -ErrorAction SilentlyContinue; "dns via gw: " + [bool]$d
