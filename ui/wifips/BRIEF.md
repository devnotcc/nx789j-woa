# Round PS-1: Wi-Fi power saving in nxpeach (802.11 station power save + firmware sleep)

Research + code round for Gemini (Antigravity). Work style as before: small steps, `done-1`, `done-2`, ... written into
this folder the moment a step is finished or you stop; `TEST.md` section per switch. Don't wait for permission between
steps. Test results come back in `RESULTS.md` (written by Claude).

## Hard rules
- Write ONLY inside `C:\zte\woa-redmagic\ui\wifips\`. Read anything under `C:\zte\woa-redmagic\`.
- To change the driver, copy the CURRENT production source `C:\zte\woa-redmagic\ui\wifi\nxpeach\*` (mode 11, used with the
  WiFiCx front end `ui\wifi\nxwifi`) to `ui\wifips\nxpeach\` and work there; keep `build.sh` working (WSL clang).
  `ui\wifi5g\nxpeach\` is a separate experimental fork - do not merge from it.
- Do NOT connect to the phone (no SSH/adb/EDL/network). Claude builds, signs, installs and tests.
- Never touch firmware/BDF files, partitions, UEFI. No PMIC/RPMh/TLMM/GIC access. Never write SSID/passphrase/PMK/BSSID/MAC.
- Every new behaviour behind a registry switch in nxpeach `Parameters`, DEFAULT OFF, so today's working connection is
  unchanged. Cite every WMI command id, param id and value: file + function + offset in `ui\wifi5g\ref\qca_cld3_peach_v2.ko`
  (stock Android host driver for this exact chip, has symtab) and/or public qcacld-3.0 source names.

## State
- Wi-Fi works on 2.4 GHz (WPA2, DHCP, ~40 Mbit/s) with the native Windows UI. nxpeach keeps the chip fully awake: no
  station power save (no PS-Poll/U-APSD/legacy PS), no firmware/MHI low-power, device stays in D0 through Modern Standby
  (`wifi\drv\TEST.md` ~line 715). The phone's idle/standby battery drain is the target.
- Relevant code: `ui\wifi\nxpeach\peach_ce.c` (WMI send helpers, WMI_INIT, PDEV params), `peach_sta.c` (connect / vdev up,
  peer, keys), `peach_mhi.c` (MHI states), `nxpeach.c` (D0Entry/D0Exit).

## Steps
1. (done-1) From `qca_cld3_peach_v2.ko`: exactly what Android sends to put a connected STA into power save
   (`wma_enable_sta_ps_mode`, `wma_set_sta_ps_param` / `wmi_unified_set_sta_ps_mode`, `WMI_STA_POWERSAVE_MODE_CMDID`,
   `WMI_STA_POWERSAVE_PARAM_CMDID` with RX_WAKE_POLICY / TX_WAKE_THRESHOLD / PSPOLL_COUNT / INACTIVITY_TIME, DTIM/listen
   interval, `WMI_PDEV_PARAM_*` power params, `gEnableBmps`/`gEnableImps`/`gDataInactivityTimeout`/listen interval values
   in `ui\wifi5g\ref\peach_v2\etc_WCNSS_qcom_cfg.ini`), when it sends them (after connect / on screen off) and the exact
   TLV layouts. Also: what the host does for MHI/PCIe low power on idle (cnss2.ko: `cnss_pci_*suspend*`, MHI M2/M3,
   `cnss_auto_suspend`), split into "safe now" vs "needs D-state work". Deliverable `ANALYSIS.md`.
2. (done-2) Implement STA power save after connect, behind `PsEnable` (default 0) with sub-switches for each parameter,
   counters/ack status in the registry (`PsModeSent`, `PsParamSent`, `PsLastStatus`), and a way to turn it back off at
   runtime (registry re-read or on reconnect). Keep the data path working (PS-Poll / wake on TX).
3. (done-3) Only if step 1 shows it's straightforward: MHI M2 (link idle) support behind `MhiLowPower` (default 0).
   Otherwise write the plan only.
TEST.md: install, which switch, what to read back, how to measure (Claude has battery/USB current telemetry), rollback.
