# Round 15: RX reuse works, but mirrored frames are not parsed and 5 GHz is still empty

Same rules as `BRIEF.md` / `BRIEF14.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing, never
write real SSIDs/BSSIDs into files, keep `owner` lines and `*.r*` backups. Finish by creating `wifi\drv\done15` last.

## Verified on the phone, 2026-12-01 19:15-19:19 (your 0.14.0.0, unchanged, mode 8, US, 39 channels)
| Run | HttMgmtMirror | ScanCompleted | ScanMgmtSeen (WMI) | ScanDpMgmtSeen | BSS | HttRxStats (first 12 words) |
|---|---|---|---|---|---|---|
| A | default (effective 1), ScanRepeat 2 | 2 | 0 | 0 | 0 | 0xfff 0xfff 0x7fe 0 0x10 0x10 0 0 0x10 0 0 0 ... 0x10 at word 16, 1 at word 19 |
| B | default (effective 1), ScanRepeat 2 | 2 | 0 | 0 | 0 | same pattern with 0x15 (21) |
| C | **0**, ScanRepeat 1 | 1 | **7** | 0 | **5** (all 2.4 GHz) | 0xfff 0xfff 0x7fe 0 ... 0 ... 1 at word 19 |
All runs: `ScanPhase=scan-complete`, NtStatus 0, vdev deleted, firmware healthy (0x201), `ScanActiveByBand` 11/10,
`ScanPassiveByBand` 0/18, `ScanForeignByBand` 22/56 (2 scans), `ScanDiagEvents` 0x1ef (0x1d011 diagnostics).

Reading: with the mirror filter ON, the firmware stops delivering mgmt frames over WMI and DMA buffers do come back
(16/21 returned + reposted), but the host DMA parser accepts **none** of them (`ScanDpMgmtSeen=0`, no rejected count
either). With the filter OFF we are back to round 13 (a handful of WMI MGMT_RX, 2.4 GHz only).

## Tasks
1. Fix the DMA/REO (or monitor-status) management-frame parse for Peach v2 / QCC2072 descriptors: which ring the
   mirrored frames land on, RX TLV/descriptor layout (`wifi7-hal_qcc2072.*`, `wifi7-dp_rx.c`), msdu start/end, the
   802.11 header offset, frequency/RSSI source. Add per-ring counters: returned buffers, TLVs seen by tag, frames
   classified (mgmt/ctrl/data), rejected with reason. Keep payload bytes out of files.
2. With the filter OFF the WMI path still delivers only ~7 frames and nothing on 5 GHz although 5 GHz APs are
   present at strong signal. Check what Linux ath12k does for WCN7850-class scans that we don't (e.g.
   `WMI_SCAN_EVENT` handling, `scan_ctrl_flags_ext`, `WMI_PDEV_SET_PARAM`s like `pdev_param_mgmt_rx_*`, chain masks
   per band, whether probes go out on 5 GHz: check our probe IE / supported rates for 5 GHz, OFDM-only rates).
3. Keep `HttMgmtMirror` as a switch but default it to whichever path you prove is complete; keep `ScanRepeat`.
4. Same bar: version 0.15.0.0, build + package, TEST.md, PLAN.md, then `wifi\drv\done15` last.
