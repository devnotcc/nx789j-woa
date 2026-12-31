# firstboot.ps1: runs ONCE from SetupComplete.cmd (SYSTEM, end of Windows setup, before the first logon) on an image
# prepared by tools\win\provision_offline.ps1. Creates the root-enumerated driver devices, registers the boot tasks,
# sets up the USB cable link, stages the ACPI override (touch + USB-C connector), arms Wi-Fi, then reboots once.
# The setup boot itself keeps the stock ACPI tables, so USB host mode (powered hub) works exactly as on a bare install.
# Log: C:\peach-stage1\setup\firstboot.log. Re-running it is safe (it skips what exists).
$ErrorActionPreference = 'Continue'
$St = 'C:\peach-stage1'
$log = "$St\setup\firstboot.log"
function L($m) { "{0:yyyy-MM-dd HH:mm:ss} $m" -f (Get-Date) | Tee-Object -FilePath $log -Append }
$opt = Get-Content "$St\setup\options.json" -Raw | ConvertFrom-Json
L "firstboot start (wifi=$($opt.Wifi) bt=$($opt.Bt))"

# 0. Trust the test certificate, then the registry setup the drivers read at start (values = development phone at park time).
certutil -addstore Root "$St\setup\NX789J-Test.cer" | Out-Null; L "cert Root -> $LASTEXITCODE"
certutil -addstore TrustedPublisher "$St\setup\NX789J-Test.cer" | Out-Null; L "cert TrustedPublisher -> $LASTEXITCODE"
$svc = 'HKLM:\SYSTEM\CurrentControlSet\Services'
function Dw($path, $vals) { New-Item $path -Force | Out-Null; foreach ($n in $vals.Keys) { New-ItemProperty $path -Name $n -Value ([int]$vals[$n]) -PropertyType DWord -Force | Out-Null } }
Dw 'HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl' @{ AutoReboot = 1; CrashDumpEnabled = 3; DisplayParameters = 1 }
foreach ($s in @(@('nxwdt', 'system', 'NX789J crash recovery'), @('nxclk', 'auto', 'NX789J CPU DVFS'), @('nxtemp', 'auto', 'NX789J temperatures + fan'), @('nxufs', 'auto', 'NX789J storage link'))) {
  if (!(Get-Service $s[0] -ErrorAction SilentlyContinue)) { sc.exe create $s[0] type= kernel start= $s[1] binPath= "System32\drivers\$($s[0]).sys" DisplayName= $s[2] | Out-Null }
  L "service $($s[0]): $LASTEXITCODE"
}
Dw "$svc\nxwdt\Parameters" @{ Reset = 1; ResetDelayMs = 3000; Wdt = 1; BiteMs = 60000 }
foreach ($s in 'nxwdt', 'nxclk', 'nxtemp', 'nxufs') { sc.exe start $s | Out-Null }
Dw "$svc\nxtouch\Parameters" @{ Arm = 2 }      # persistent, Arm2FailCount failsafe disarms after 2 failed boots
Dw "$svc\nxbatt\Parameters" @{ Arm = 2 }
Dw "$svc\nxwifi\Parameters" @{ Arm = 2 }
Dw "$svc\nxbt\Parameters" @{ Mode = 3; StartDelayMs = 3000; Baud = 17 }
if ($opt.Wifi) {   # = peachparams.ps1 -Mode 11 -WlanArm 2; BhiArm is set in step 6 together with the ESP flags
  Dw "$svc\nxpeach\Parameters" @{ SmmuShare = 1; MhiRddm = 1; MhiStockEvents = 0; MhiSkipIpcr = 0; MhiReadMisc = 0; QmiMemMax = 0xafffffff
    QmiMemAlign = 0x10000; QmiForceDelayed = 0; QmiTmeContinue53 = 1; QmiQdssConfig = 1; QmiCalIndications = 1; QmiReadyWaitMs = 60000
    LineGsiv = 0; HttMgmtMirror = 0; ImsiMode = 11; WlanArm = 2; BhiArm = 0 }
  New-ItemProperty "$svc\nxpeach\Parameters" -Name BhiFirmwarePath -Value "$St\fw\amss20.bin" -PropertyType String -Force | Out-Null
}
L 'registry: CrashControl, nxwdt/nxclk/nxtemp, nxtouch/nxbatt/nxwifi/nxbt/nxpeach parameters'

# 1. Modern Standby freezes this phone (open bug): never enter it.
powercfg /change standby-timeout-ac 0; powercfg /change standby-timeout-dc 0
powercfg /change hibernate-timeout-ac 0; powercfg /change hibernate-timeout-dc 0
L 'standby/hibernate timeouts set to never'
# Windows also hibernates by itself after some battery loss in standby. Here that is a power-off, and the next start may hang.
powercfg /h off; L "hibernation off -> $LASTEXITCODE"
# The account from unattend.xml (nx) has a blank password. Windows lets it expire after 42 days, and then the automatic sign-in fails.
try { Set-LocalUser -Name nx -PasswordNeverExpires $true -ErrorAction Stop; L 'account nx: password does not expire' } catch { L "account nx: $($_.Exception.Message)" }

# 2. Root-enumerated devices (what 'devcon install <inf> <hwid>' does): create the devnode, then install the driver.
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class NxDev {
  [StructLayout(LayoutKind.Sequential)] struct SP_DEVINFO_DATA { public int cbSize; public Guid ClassGuid; public int DevInst; public IntPtr Reserved; }
  [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool SetupDiGetINFClass(string inf, out Guid cls, StringBuilder name, int size, out int req);
  [DllImport("setupapi.dll", SetLastError=true)] static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid cls, IntPtr hwnd);
  [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool SetupDiCreateDeviceInfo(IntPtr set, string name, ref Guid cls, string desc, IntPtr hwnd, int flags, ref SP_DEVINFO_DATA d);
  [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool SetupDiSetDeviceRegistryProperty(IntPtr set, ref SP_DEVINFO_DATA d, int prop, byte[] buf, int size);
  [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiCallClassInstaller(int fn, IntPtr set, ref SP_DEVINFO_DATA d);
  [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
  [DllImport("newdev.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool UpdateDriverForPlugAndPlayDevices(IntPtr hwnd, string hwid, string inf, int flags, out bool reboot);
  public static string Install(string inf, string hwid) {
    Guid cls; StringBuilder name = new StringBuilder(64); int req;
    if (!SetupDiGetINFClass(inf, out cls, name, 64, out req)) return "GetINFClass " + Marshal.GetLastWin32Error();
    IntPtr set = SetupDiCreateDeviceInfoList(ref cls, IntPtr.Zero);
    try {
      SP_DEVINFO_DATA d = new SP_DEVINFO_DATA(); d.cbSize = Marshal.SizeOf(d);
      if (!SetupDiCreateDeviceInfo(set, name.ToString(), ref cls, null, IntPtr.Zero, 1 /*DICD_GENERATE_ID*/, ref d)) return "CreateDeviceInfo " + Marshal.GetLastWin32Error();
      byte[] ids = Encoding.Unicode.GetBytes(hwid + "\0\0");
      if (!SetupDiSetDeviceRegistryProperty(set, ref d, 1 /*SPDRP_HARDWAREID*/, ids, ids.Length)) return "SetHardwareId " + Marshal.GetLastWin32Error();
      if (!SetupDiCallClassInstaller(0x19 /*DIF_REGISTERDEVICE*/, set, ref d)) return "RegisterDevice " + Marshal.GetLastWin32Error();
    } finally { SetupDiDestroyDeviceInfoList(set); }
    bool reboot;
    if (!UpdateDriverForPlugAndPlayDevices(IntPtr.Zero, hwid, inf, 1 /*INSTALLFLAG_FORCE*/, out reboot)) return "UpdateDriver " + Marshal.GetLastWin32Error();
    return reboot ? "ok (reboot needed)" : "ok";
  }
}
"@
$root = @(@('nxbatt', 'root\nxbatt'), @('nxkeys', 'root\nxkeys'))
if ($opt.Bt) { $root += , @('nxbt', 'root\nxbt'); if (Test-Path "$St\pkg\nxhfp\nxhfp.inf") { $root += , @('nxhfp', 'root\nxhfp') } }
if ($opt.Wifi) { $root += , @('nxwifi', 'root\nxwifi') }
foreach ($r in $root) {
  $have = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $r[1] }
  if ($have) { L "$($r[1]) exists ($($have[0].Status))"; continue }
  L "$($r[1]): $([NxDev]::Install("$St\pkg\$($r[0])\$($r[0]).inf", $r[1]))"
}
# PnP packages for the ACPI/PCI devices that appear after the reboot (touch, USB-C connector, Wi-Fi chip): stage them now.
foreach ($d in 'nxtouch', 'nxucm', 'nxpeach') { if (Test-Path "$St\pkg\$d\$d.inf") { pnputil /add-driver "$St\pkg\$d\$d.inf" /install | Out-Null; L "pnputil $d -> $LASTEXITCODE" } }

# 3. Boot tasks: autoarm (re-asserts the ADSP flag, re-arms Wi-Fi after healthy boots, max 3 failed in a row) + wifikeep.
Set-Content "$St\adsp.enabled" 1
$set = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Minutes 10) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
$sys = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
if ($opt.Wifi) {
  Set-Content "$St\autoarm.enabled" 1
  Register-ScheduledTask -TaskName 'nx-wifi-autoarm' -Trigger (New-ScheduledTaskTrigger -AtStartup) -Principal $sys -Settings $set -Force `
    -Action (New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -ExecutionPolicy Bypass -File $St\autoarm.ps1") | Out-Null
  $keep = New-ScheduledTaskSettingsSet -ExecutionTimeLimit ([TimeSpan]::Zero) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1)
  Register-ScheduledTask -TaskName 'nx-wifi-keep' -Trigger (New-ScheduledTaskTrigger -AtStartup) -Principal $sys -Settings $keep -Force `
    -Action (New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File $St\wifikeep.ps1") | Out-Null
  L 'tasks nx-wifi-autoarm + nx-wifi-keep registered'
} else {
  # no Wi-Fi: a small task that only keeps the ADSP one-shot flag armed (the persistent \EFI\nx\adsp flag already covers it)
  L 'no Wi-Fi firmware staged: Wi-Fi tasks skipped'
}

# 4. USB cable link to a PC (USB function config + nxlink service, which also drives the host/device role).
try { & "$St\usbfncfg.ps1" | Out-Null; L 'usbfncfg done' } catch { L "usbfncfg failed: $_" }
try { & "$St\nxlink\install.ps1" | Out-Null; L "nxlink: $((Get-Service nxlink -ErrorAction SilentlyContinue).Status)" } catch { L "nxlink install failed: $_" }
# default role = host until nxlink sees a PC (key may not exist before the URS device enumerates: create it)
$urs = 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\QCOM0C8B\0\Device Parameters'
try { if (Test-Path (Split-Path $urs)) { New-Item $urs -Force | Out-Null; Set-ItemProperty $urs RoleSwitchMode 1 -Type DWord; L 'RoleSwitchMode 1' } } catch { L "RoleSwitchMode: $_" }

# USB hubs: restart the USB 2 signal booster after every unplug as Android does (nxucm writes six PMIC registers for it), and keep the
# USB controller awake, because plugging something in does not wake it on this phone.
try { New-Item 'HKLM:\SYSTEM\CurrentControlSet\Services\nxucm\Parameters' -Force | Out-Null
  Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxucm\Parameters' RptHost 1 -Type DWord
  & "$St\usbnosleep.ps1" | Out-Null; L 'USB: booster restart on, power saving off' } catch { L "USB power saving: $_" }

# 5. ACPI override (adds \_SB.NXTS touch + \_SB.UCSI connector, URS role switch). Active from the next boot.
& "$St\acpiov.ps1" -Aml "$St\setup\dsdt_nx789j.aml" | ForEach-Object { L $_ }

# 6. Arm Wi-Fi for the next boot (BhiArm + ESP pcie-once/peach-v2m-once), exactly like autoarm does after a healthy boot.
if ($opt.Wifi) {
  Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters' BhiArm 1 -Type DWord
  & "$St\v2m_boot.ps1" -NoReboot | Out-Null
  L 'Wi-Fi armed for next boot'
}

Set-Content "$St\setup\firstboot.done" (Get-Date -Format s)
L 'firstboot done, rebooting in 60 s (touch, USB-C roles and Wi-Fi start on the next boot)'
shutdown /r /t 60 /c "NX789J first-boot setup done, restarting once"
