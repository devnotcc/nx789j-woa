# Battery & Power-Mode UI Test Runbook (`ui\power\`)

## Files to Sign & Deploy
1. `C:\zte\woa-redmagic\ui\power\nxbatt\package\` (`nxbatt.sys`, `nxbatt.inf`)
2. `C:\zte\woa-redmagic\ui\power\nxclk\nxclk.sys` (standalone kernel service binary; sign with `..\drivers\sign.ps1` / `signtool`)

---

## 1. Install (on the phone over SSH PowerShell as Administrator)

### A. Update `nxbatt`
```powershell
pnputil /add-driver .\nxbatt\nxbatt.inf /install
# Ensure Arm=2 (persistent) is set:
Set-ItemProperty -Path HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters -Name Arm -Type DWord -Value 2
# Restart root\nxbatt (or reboot):
$bat = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXBATT*" }
Disable-PnpDevice -InstanceId $bat.InstanceId -Confirm:$false
Enable-PnpDevice  -InstanceId $bat.InstanceId -Confirm:$false
```

### B. Update `nxclk`
```powershell
Stop-Service nxclk -ErrorAction SilentlyContinue
Copy-Item .\nxclk\nxclk.sys C:\Windows\System32\drivers\nxclk.sys -Force
Start-Service nxclk
```
*(If `nxclk` is installed under a custom path, check `(Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxclk).ImagePath` and copy to that path.)*

---

## 2. What to Check

### Battery UI & WMI / WinRT checks (SSH PowerShell)
```powershell
# 1. WMI root\wmi battery classes (used by Windows 11 Power & battery UI)
Get-CimInstance -Namespace root\wmi -ClassName BatteryStatus | Format-List
Get-CimInstance -Namespace root\wmi -ClassName BatteryStaticData | Format-List
Get-CimInstance -Namespace root\wmi -ClassName BatteryFullChargedCapacity | Format-List
Get-CimInstance -Namespace root\wmi -ClassName BatteryRuntime | Format-List

# 2. WinRT Battery API (used by Quick Settings / Taskbar)
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$agg = [Windows.Devices.Power.Battery, Windows.Devices.Power, ContentType=WindowsRuntime]::AggregateBattery
$rep = $agg.GetReport()
$rep | Format-List Status, RemainingCapacityInMilliwattHours, FullChargeCapacityInMilliwattHours, ChargeRateInMilliwatts
```

### On-screen Battery UI checks
1. **Taskbar**: Battery icon shows current charge level + plug/charging badge when USB-C is connected; unplugging updates within ~3 seconds.
2. **Quick Settings**: Battery percentage and estimated time / charging state appear at the bottom of Quick Settings.
3. **Settings > System > Power & battery**: Shows real battery %, charging/discharging/plugged-in state, and time estimate.

### Power Mode -> `nxclk` checks
In **Settings > System > Power & battery > Power mode** (or `powercfg /setactive` / Energy Saver toggle in Quick Settings):
1. Switch to **Best power efficiency** (or turn on Energy Saver), wait 2 s, check:
   ```powershell
   Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxclk |
     Select-Object PowerMode, Eco, Cur0, MHz0, Cur1, MHz1, OverlayClass, PersonalityClass, EnergySaver, AcDc, PowerCbCount
   ```
   Expected: `PowerMode = 0`, `Eco = 1`, `Cur0 <= 10` (<= 2400 MHz), `Cur1 <= 9` (<= 3072 MHz).
2. Switch to **Balanced**, wait 2 s:
   Expected: `PowerMode = 1`, `Eco = 0`, `Cur0` / `Cur1` scale dynamically with load up to level 15.
3. Switch to **Best performance**, wait 2 s:
   Expected: `PowerMode = 2`, `Eco = 0`, `Cur0 >= 8`, `Cur1 >= 6` (pegged at max clocks `Cur0 = 15`, `Cur1 = 15` unless firmware thermally caps).

---

## 3. Diagnostics

```powershell
# nxbatt diagnostics
Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxbatt\Parameters |
  Select-Object Phase, InitStatus, Rounds, QueryTagCnt, QueryInfoMask, QueryInfoUnsupported, QueryStatusCnt, SetNotifyCnt, WmiCnt, NotifyCnt, LastCap, LastFull, LastPowerState, BattStatus, BattCapacity, UsbOnline

# nxclk diagnostics
Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxclk |
  Select-Object PowerMode, AcDc, EnergySaver, Epp, OverlayClass, PersonalityClass, PowerCbCount, Eco, Cur0, MHz0, Cur1, MHz1, SocC10, Throttle, LastStatus
```

---

## 4. Rollback to Today's State

```powershell
# Roll back nxbatt
pnputil /add-driver C:\zte\woa-redmagic\adsp\nxbatt\package\nxbatt.inf /install

# Roll back nxclk (or disable power-mode following without replacing binary)
Set-ItemProperty -Path HKLM:\SYSTEM\CurrentControlSet\Services\nxclk -Name FollowPowerMode -Type DWord -Value 0
# Or restore original binary:
Stop-Service nxclk
Copy-Item C:\zte\woa-redmagic\drivers\nxclk\nxclk.sys C:\Windows\System32\drivers\nxclk.sys -Force
Start-Service nxclk
```
