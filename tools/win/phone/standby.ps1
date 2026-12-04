# standby.ps1: let the phone enter Modern Standby (display/standby timeout 1 min) and log the Wi-Fi link every 5 s
# for 6 min; restores timeouts (monitor ac 0 / dc 30, standby 0). Output C:\peach-stage1\standby.txt. Via standby_start.ps1.
$o = 'C:\peach-stage1\standby.txt'
function W($m) { "{0:HH:mm:ss} $m" -f (Get-Date) | Add-Content $o }
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
try {
  powercfg /change monitor-timeout-ac 1; powercfg /change standby-timeout-ac 1
  powercfg /change monitor-timeout-dc 1; powercfg /change standby-timeout-dc 1
  W 'timeouts 1 min'
  $end = (Get-Date).AddMinutes(6)
  while ((Get-Date) -lt $end) {
    $a = (Get-NetAdapter -Name 'NX Wi-Fi' -ErrorAction SilentlyContinue).Status
    $ip = (Get-NetIPAddress -InterfaceAlias 'NX Wi-Fi' -AddressFamily IPv4 -ErrorAction SilentlyContinue | Select-Object -First 1).IPAddress
    $ok = if ($ip -and $ip -notlike '169.254*') { (& ping.exe -n 1 -w 1500 -S $ip 1.1.1.1 | Select-String 'TTL=').Count } else { -1 }
    W "adapter=$a ping=$ok phase=$((Get-ItemProperty $k).ConnectPhase) reconnects=$((Get-ItemProperty $k).LinkReconnects)"
    Start-Sleep 5
  }
} finally {
  powercfg /change monitor-timeout-ac 0; powercfg /change standby-timeout-ac 0
  powercfg /change monitor-timeout-dc 30; powercfg /change standby-timeout-dc 0
  W 'timeouts restored'
  Get-WinEvent -FilterHashtable @{LogName='System'; StartTime=(Get-Date).AddMinutes(-8); ProviderName='Microsoft-Windows-Kernel-Power'} -ErrorAction SilentlyContinue |
    ForEach-Object { W ("event {0:HH:mm:ss} id {1}" -f $_.TimeCreated, $_.Id) }
  'DONE' | Add-Content $o
}
