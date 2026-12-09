# Wi-Fi UI Test Runbook (`ui\wifi\`)

## Packages to Sign & Deploy
1. `C:\zte\woa-redmagic\ui\wifi\nxpeach\package\` (`nxpeach.sys`, `nxpeach.inf`)
2. `C:\zte\woa-redmagic\ui\wifi\nxwifi\package\` (`nxwifi.sys`, `nxwifi.inf`)

Sign both packages with `..\drivers\sign.ps1` (generates `.cat` and signs `.sys` + `.cat` with the test-signing cert).

---

## 1. Install (on the phone over SSH PowerShell as Administrator)

1. **Disable the old virtual Ethernet adapter (`nxwlan`)** (keep it installed for instant rollback):
   ```powershell
   Disable-PnpDevice -InstanceId (Get-PnpDevice -FriendlyName "NX789J Wi-Fi" -ErrorAction SilentlyContinue).InstanceId -Confirm:$false
   ```

2. **Update `nxpeach` and switch to Mode 11 (`PeachWlan`)**:
   ```powershell
   pnputil /add-driver .\nxpeach\nxpeach.inf /install
   Set-ItemProperty -Path HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters -Name ImsiMode -Type DWord -Value 11
   ```
   Restart the Peach PCI device (or reboot):
   ```powershell
   $peach = Get-PnpDevice | Where-Object { $_.InstanceId -like "PCI\VEN_17CB&DEV_110E*" }
   Disable-PnpDevice -InstanceId $peach.InstanceId -Confirm:$false
   Enable-PnpDevice  -InstanceId $peach.InstanceId -Confirm:$false
   ```

3. **Install `nxwifi` (`root\nxwifi`)**:
   ```powershell
   pnputil /add-driver .\nxwifi\nxwifi.inf /install
   # Create the root\nxwifi devnode if not already present (devcon or pnputil /create-device on 24H2):
   pnputil /create-device /hardwareid root\nxwifi /class Net
   ```
   *(If `pnputil /create-device` is unavailable, use `devcon install .\nxwifi\nxwifi.inf root\nxwifi`.)*

4. **Ensure `WlanSvc` (WLAN AutoConfig) is set to Automatic and running**:
   ```powershell
   Set-Service -Name WlanSvc -StartupType Automatic
   Start-Service WlanSvc
   ```

---

## 2. What to Check

### Command-line checks (SSH PowerShell)
```powershell
Get-Service WlanSvc
Get-NetAdapter | Format-Table Name, InterfaceDescription, MediaType, Status, LinkSpeed
netsh wlan show drivers
netsh wlan show interfaces
netsh wlan show networks mode=bssid
```
Expected:
- `WlanSvc` status = `Running`.
- `Get-NetAdapter` shows `NX789J Wi-Fi (WiFiCx)` with `MediaType` = `Native 802.11` (not `802.3`).
- `netsh wlan show networks` lists nearby 2.4 GHz networks with signal % and WPA2-Personal / Open security.

### On-screen UI checks
1. **Quick Settings**: Wi-Fi tile is present; clicking the arrow opens the Wi-Fi network list.
2. **Settings > Network & internet > Wi-Fi**: Wi-Fi toggle is present and On; "Show available networks" lists networks with signal bars.
3. **Connect**: Pick a 2.4 GHz network, enter the passphrase in the Windows UI, click Connect.
   - Verify DHCP IPv4 address (`ipconfig`), internet/LAN ping, and signal bars in taskbar + Quick Settings.
4. **Disconnect & Reconnect**: Disconnect in Quick Settings, then reconnect.
5. **Reboot persistence**: Reboot the phone (`shutdown /r /t 0`). After boot, verify `WlanSvc` starts and Windows automatically reconnects to the saved profile without any registry credentials.

---

## 3. Diagnostics (if something fails)

Check both driver parameter keys from SSH:
```powershell
Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters |
  Select-Object EffectiveImsiMode, WlanMode, WlanPhase, WlanStatus, WlanBound, WlanScans, WlanBssFound, WlanConnects, WlanConnectStatus, WlanKeysInstalled, WlanDisconnects, WlanTxOk, WlanTxFail, WlanRxData, WlanRxEapol, WlanRssi

Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxwifi\Parameters |
  Select-Object Phase, LastError, PeachBound, CmdCount, LastCmd, ScanCount, BssIndicated, ConnectCount, ConnectResult, KeyCount, DisconnectCount, TxPkts, RxPkts, RxDrop
```

What to look for:
- `WlanBound = 1` and `PeachBound = 1`: `\Callback\NxPeachWlan` rendezvous succeeded.
- `ScanCount > 0` and `BssIndicated > 0`: scan completed and BSS entries reached `WlanSvc`.
- `ConnectCount > 0`, `ConnectResult = 0`, `WlanRxEapol >= 2`, `KeyCount >= 2`: 802.11 association + Windows 4-way handshake + CCMP PTK/GTK install succeeded.

---

## 4. Rollback to Today's State

```powershell
# Disable nxwifi
Disable-PnpDevice -InstanceId (Get-PnpDevice -FriendlyName "NX789J Wi-Fi (WiFiCx)" -ErrorAction SilentlyContinue).InstanceId -Confirm:$false

# Switch nxpeach back to Mode 10 (nxlink + nxwlan)
Set-ItemProperty -Path HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters -Name ImsiMode -Type DWord -Value 10
$peach = Get-PnpDevice | Where-Object { $_.InstanceId -like "PCI\VEN_17CB&DEV_110E*" }
Disable-PnpDevice -InstanceId $peach.InstanceId -Confirm:$false
Enable-PnpDevice  -InstanceId $peach.InstanceId -Confirm:$false

# Re-enable nxwlan
Enable-PnpDevice -InstanceId (Get-PnpDevice -FriendlyName "NX789J Wi-Fi" -ErrorAction SilentlyContinue).InstanceId -Confirm:$false
```
