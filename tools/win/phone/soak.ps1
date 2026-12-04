param([int]$Minutes = 10)
$ip = (Get-NetIPAddress -InterfaceAlias 'NX Wi-Fi' -AddressFamily IPv4 -ErrorAction SilentlyContinue | Select-Object -First 1).IPAddress
if (-not $ip -or $ip -like '169.254*') { 'no lease'; exit }
$end = (Get-Date).AddMinutes($Minutes); $sent=0; $lost=0; $rtt=@(); $m=0
while ((Get-Date) -lt $end) {
  $p = & ping.exe -n 20 -w 1000 -S $ip 1.1.1.1
  $sent += 20; $l = ($p | Select-String 'Lost = (\d+)').Matches.Groups[1].Value; $lost += [int]$l
  $a = ($p | Select-String 'Average = (\d+)ms').Matches.Groups[1].Value; if ($a) { $rtt += [int]$a }
  $m++
  if ($m % 3 -eq 0) {
    $d = & curl.exe -s -o NUL -w "%{http_code} %{speed_download}" --interface $ip --max-time 30 "https://speed.cloudflare.com/__down?bytes=10000000"
    $u = & curl.exe -s -o NUL -w "%{http_code} %{speed_upload}" --interface $ip --max-time 30 -X POST --data-binary "@C:\Windows\System32\ntoskrnl.exe" https://speed.cloudflare.com/__up
    "{0:HH:mm:ss} ping lost {1}/{2} avg {3}ms | down {4} | up {5}" -f (Get-Date), $lost, $sent, $a, $d, $u
  }
}
"TOTAL ping lost $lost/$sent, rtt avg $([math]::Round(($rtt | Measure-Object -Average).Average,1)) ms"
