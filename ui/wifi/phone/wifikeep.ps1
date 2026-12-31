# wifikeep.ps1 (boot task, SYSTEM): keep the WiFiCx "Wi-Fi" adapter connected. WlanSvc stops auto-connecting after a run of
# failed attempts (and netsh connect is blocked by the location-privacy gate), so every 20 s, if "Wi-Fi" is not Up, ask WlanSvc
# to connect the first all-user profile via WlanConnect (works without location consent). Logs to C:\peach-stage1\wifikeep.log.
$log = 'C:\peach-stage1\wifikeep.log'
function L($m) { "{0:yyyy-MM-dd HH:mm:ss} $m" -f (Get-Date) | Add-Content $log }
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class NxWlan {
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
  public struct P { public int mode; public string profile; public IntPtr ssid; public IntPtr bssids; public int bssType; public int flags; }
  [DllImport("wlanapi.dll")] static extern int WlanOpenHandle(int v, IntPtr r, out int nv, out IntPtr h);
  [DllImport("wlanapi.dll")] static extern int WlanConnect(IntPtr h, ref Guid g, ref P p, IntPtr r);
  [DllImport("wlanapi.dll")] static extern int WlanCloseHandle(IntPtr h, IntPtr r);
  public static int Connect(Guid g, string prof) { int nv; IntPtr h; int e = WlanOpenHandle(2, IntPtr.Zero, out nv, out h); if (e != 0) return e;
    P p = new P(); p.mode = 0; p.profile = prof; p.bssType = 1; e = WlanConnect(h, ref g, ref p, IntPtr.Zero); WlanCloseHandle(h, IntPtr.Zero); return e; }
}
"@
$down = 0; $n = 0; $sick = 0; $fix = [datetime]::MinValue
while ($true) {
  # Normal case, checked without WMI (Get-PnpDevice/Get-NetAdapter keep WmiPrvSE busy): Wi-Fi is up, nothing to do.
  $up = $false
  try { foreach ($i in [Net.NetworkInformation.NetworkInterface]::GetAllNetworkInterfaces()) { if ($i.Name -eq 'Wi-Fi' -and "$($i.OperationalStatus)" -eq 'Up') { $up = $true } } } catch { }
  if ($up) { if ($down -or $n) { L 'Wi-Fi Up'; $n = 0 }; $down = 0; $sick = 0; Start-Sleep 30; continue }
  # Windows gives up on the whole adapter after some driver errors (device shows FAILED): restart it, at most every 5 minutes.
  # A device that somebody switched off (DISABLED) is left alone.
  $dev = Get-PnpDevice -InstanceId 'ROOT\NET\0001' -ErrorAction SilentlyContinue
  if ($dev -and "$($dev.Problem)" -match 'FAILED') { $sick++ } else { $sick = 0 }
  if ($sick -ge 2 -and ((Get-Date) - $fix).TotalMinutes -ge 5) {
    $fix = Get-Date; $sick = 0; L "Wi-Fi device $($dev.Problem): restarting it"
    pnputil /restart-device 'ROOT\NET\0001' | Out-Null; Start-Sleep 5
  }
  $a = Get-NetAdapter -Name 'Wi-Fi' -ErrorAction SilentlyContinue
  if ($a -and $a.Status -ne 'Up') {
    if (++$down -ge 2) {
      $prof = netsh wlan show profiles interface="Wi-Fi" | Select-String 'All User Profile' | Select-Object -First 1
      if ($prof) {
        $e = [NxWlan]::Connect([Guid]$a.InterfaceGuid, $prof.ToString().Split(':',2)[1].Trim())
        if (($n++ % 15) -eq 0) { L "Wi-Fi $($a.Status): WlanConnect -> $e" }
      }
      $down = 0
    }
  } else { if ($down -or $n) { L 'Wi-Fi Up'; $n = 0 }; $down = 0 }
  Start-Sleep 20
}
