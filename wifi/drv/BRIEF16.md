# Round 16: 5 GHz receives nothing in any configuration. Decode the firmware log stream and find out why.

Same rules as `BRIEF15.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing, never write real
SSIDs/BSSIDs into files, keep `owner` lines and `*.r*` backups. Finish by creating `wifi\drv\done16` last.

## Owner changes since your 0.15.0.0 (current source = base)
- 0.15.0.1 `peach_scan.c` channel list: `reg_info_2` now carries MAX_TX_PWR (bits 15:8 = 2 x reg power, it was 0) and
  `info` sets WMI_CHAN_INFO_ALLOW_HE (bit 17), both as ath12k `reg.c` / `ath12k_wmi_send_scan_chan_list_cmd` do.
- 0.15.0.2 `peach_scan.c`: registry `ScanHwModeId` (0 SINGLE / 1 DBS, default 1), logged as `ScanHwModeRequested`.

## Verified on the phone, 2026-12-02 18:58-19:08 (all: scan-complete, NtStatus 0, firmware healthy 0x201)
| Run | Frames (WMI) | BSS | 5 GHz |
|---|---|---|---|
| 0.15.0.1 default (mirror 0, DBS) | 7 | 4 | 0 |
| `ScanBand=5` (explicit OFDM rates) | 0 | 0 | 0 |
| `HttMgmtMirror=1` | 0 WMI; ring 186 returned 10 buffers, `HttRxDmaReasons[1]=10` (all rejected, reason 1), `ScanDpMgmtSeen=0` | 0 | 0 |
| 0.15.0.2 `ScanHwModeId=0` (SINGLE accepted: status 0, mode 0) | 11 | 5 | 0 |
| DBS + `bdwlan.elf` instead of `bdwlan.eff` (cnss2 uses `.elf` for board 0xFF; BDF accepted 0x1e9d4) | 9 | 6 | 0 |
Always: all 39 channels visited (`ScanForeignByBand` 11/28 per scan), `ScanSurvey` all zero (no chan-stats data),
`ScanChainMasks` 3/3/3/3, every frame is 2.4 GHz and the count is low (a few beacons, probably no probe responses).
Strong dual-band APs (5 GHz at close range) are present; Android on the same phone sees them.

## Tasks
1. **Firmware log**: the 0x1d011 events (~0x1ef per scan, ~0xb0000 bytes) are the firmware diag/dbglog stream. Decode
   them (ath12k/ath11k `WMI_DIAG_EVENTID` / dbglog format, QCA "diag" message headers: timestamp, module id, msg id,
   args) into a compact ring of messages in memory and save a summarized, identity-free text dump to the registry
   (`ScanDiagText`, REG_MULTI_SZ, a few hundred lines max; module/msg ids + args, no MAC/SSID bytes). We want firmware
   complaints about channel list, regulatory, tx power, PHY/RF (5 GHz), calibration, scan.
2. Explain the `HttRxDmaReasons[1]` rejection on ring 186 and fix the decode (mirror path).
3. Compare our post-READY sequence with ath12k `ath12k_mac_radio_start` / `ath12k_core_start` / `ath12k_regd_update`
   (pdev set params, `WMI_PDEV_SET_PARAM` list, `set_current_country`/`11d`, `WMI_PDEV_BIOS_*` / SAR / geo tables,
   `WMI_SET_HW_MODE` follow-ups) and add anything missing that could gate 5 GHz RX (switch-guarded).
4. Same bar: version 0.16.0.0, build + package, TEST.md, PLAN.md, then `wifi\drv\done16` last.
