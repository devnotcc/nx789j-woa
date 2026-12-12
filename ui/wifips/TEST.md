# Round PS-1 Test Plan (`nxpeach` STA Power Save)

## 1. Build, Sign & Install
- Source: `C:\zte\woa-redmagic\ui\wifips\nxpeach\` (`DriverVer = 12/09/2026,0.22.0.0` in `nxpeach.inf`).
- Build in WSL:
  ```bash
  bash /mnt/c/zte/woa-redmagic/ui/wifips/nxpeach/build.sh
  ```
  Verify `package\nxpeach.sys` and `package\nxpeach.inf` are produced with exit code 0.
- Generate catalog (`inf2cat`), test-sign `nxpeach.sys` + `nxpeach.cat`, and install via `pnputil /add-driver nxpeach.inf /install` (or Device Manager update).

---

## 2. Registry Switches (`HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters`)

All new behaviour defaults to **OFF (`0`)**, so a fresh install with default parameters leaves today's connection unchanged.

| Value Name | Type | Default | Description |
|---|---|---:|---|
| `PsEnable` | `REG_DWORD` | `0` | Master STA power save switch (`0` = off, `1` = on). Re-read every 5 s (and immediately on link-up). |
| `PsRxWakePolicy` | `REG_DWORD` | `1` | `WMI_STA_PS_PARAM_RX_WAKE_POLICY` (`0`): `1` = PS-Poll/U-APSD, `0` = open (`0xffffffff` = skip). |
| `PsTxWakeThreshold` | `REG_DWORD` | `0` | `WMI_STA_PS_PARAM_TX_WAKE_THRESHOLD` (`1`): `0` = return to sleep after TX (`1` = always wake, `0xffffffff` = skip). |
| `PsInactivityMs` | `REG_DWORD` | `1500` | `WMI_STA_PS_PARAM_INACTIVITY_TIME` (`3`): data inactivity timeout in ms (`0xffffffff` = skip). |
| `PsUapsd` | `REG_DWORD` | `0` | `WMI_STA_PS_PARAM_UAPSD` (`4`): U-APSD AC mask (`0` = legacy PS-Poll, `0xffffffff` = skip). |
| `PsQpowerPollCount` | `REG_DWORD` | `0` | `WMI_STA_PS_PARAM_QPOWER_PSPOLL_COUNT` (`6`): `0` = skip, `>0` = max PS-Poll count. |
| `PsItoCount` | `REG_DWORD` | `0` | `WMI_STA_PS_PARAM_ITO_COUNT` (`10`): `0` = skip, `>0` = inactivity timeout retry count. |
| `PsSpecWakeMs` | `REG_DWORD` | `0` | `WMI_STA_PS_PARAM_QPOWER_MAX_TX_BEFORE_WAKE` / Spec Wake (`12`): `0` = skip. |
| `PsListenInterval` | `REG_DWORD` | `0` | `WMI_VDEV_PARAM_LISTEN_INTERVAL` (`4`, capped to `1..10`) + `WMI_VDEV_PARAM_DTIM_POLICY` (`0x47` = `2`). `0` = skip. |
| `PsModulatedDtim` | `REG_DWORD` | `0` | `WMI_VDEV_PARAM_MODULATED_DTIM` (`0xa8`): `0` = skip (Android INI uses `3`). |
| `PsMaxModulatedDtim` | `REG_DWORD` | `0` | `WMI_VDEV_PARAM_MAX_MODULATED_DTIM` (`0x7a`): `0` = skip (Android INI uses `6`). |
| `PsImpsEnable` | `REG_DWORD` | `0` | `WMI_PDEV_PARAM_IDLE_PS_CONFIG` (`0x2c` via `0x4003`): `0` = off, `1` = enable IMPS. |

---

## 3. Readback Telemetry (`Parameters`)

| Value Name | Expected (PS Off) | Expected (PS On) |
|---|---:|---:|
| `PsActive` / `WlanPsActive` | `0` | `1` |
| `PsImpsActive` | `0` | `1` (only if `PsImpsEnable=1`) |
| `PsModeSent` | `0` (or increments by 1 on toggle) | Increments by `1` on enable |
| `PsParamSent` | `0` | Increments by `>= 4` on enable (more if optional params set) |
| `PsLastStatus` | `0` | `0` (`STATUS_SUCCESS`) |

---

## 4. Test Matrix & Power Measurement

### Step A: Baseline (`PsEnable = 0`)
1. Connect to 2.4 GHz WPA2 AP, confirm DHCP IP and `ping` + throughput (~40 Mbit/s).
2. Read `Parameters`: confirm `PsActive = 0`, `PsLastStatus = 0`.
3. Measure idle connected current (mA / mW via battery/USB telemetry) for 60 s with screen on and in Modern Standby.

### Step B: Default STA Power Save (`PsEnable = 1`)
1. Set `PsEnable = 1` in `Parameters` (while connected or before connect).
2. Wait <= 5 s; read `Parameters`: confirm `PsActive = 1`, `PsModeSent >= 1`, `PsParamSent >= 4`, `PsLastStatus = 0`.
3. Verify data path still works:
   - `ping` AP / gateway (expect slightly higher idle RTT on first packet, e.g. 10–100 ms, steady on burst).
   - Run TCP throughput test and confirm no disconnects (`WlanDisconnects` unchanged).
4. Measure idle connected current for 60 s (screen on & Modern Standby) and compare delta against Step A.

### Step C: Modulated DTIM / Listen Interval (`PsEnable = 1`)
1. Set `PsEnable = 0` (wait 5 s, confirm `PsActive = 0`), then set `PsListenInterval = 3`, `PsModulatedDtim = 3`, `PsMaxModulatedDtim = 6`, and `PsEnable = 1`.
2. Confirm `PsActive = 1`, `PsLastStatus = 0`, data path stays alive, and measure idle standby current delta.

### Step D: Runtime Disable
1. While connected with `PsActive = 1`, set `PsEnable = 0`.
2. Wait <= 5 s; confirm `PsActive = 0`, `PsModeSent` incremented, `PsLastStatus = 0`, and RTT returns to baseline.

---

## 5. MHI Low Power Status
- MHI M2/M3 is **not** enabled in Round PS-1. As documented in `ANALYSIS.md`, `peach_ce.c` and `peach_dp.c` access BAR MMIO directly without `WakeDb` refcounting, and `nxpeach.c` stays in D0. Implementing MHI M2 safely requires wrapping all BAR MMIO accesses with `WakeDb` get/put and adding M1->M2 event handling in `peach_mhi.c`.

---

## 6. Rollback
1. **Runtime rollback**: Set `PsEnable = 0` (and `PsImpsEnable = 0`) in `Parameters`; driver disables STA PS within 5 s without reboot.
2. **Driver rollback**: Reinstall previous `ui\wifi\nxpeach\package\nxpeach.inf` (`0.21.6.0`) via `pnputil` or Device Manager "Roll Back Driver".
