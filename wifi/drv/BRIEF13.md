# Round 13: the scan runs on air, but no frames reach the host and the firmware asserts. Add the HTT RX setup.

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone (no ssh/adb/fastboot/EDL, never
contact the phone's address), publish nothing, do not delete `*.r*` backups, keep every line tagged `owner`.
Finish by creating `wifi\drv\done13` (last step, also if blocked).

## Verified on the phone, 2026-12-01 18:40 (your 0.12.0.0 + owner fixes = 0.12.0.1, current source = base)
Owner fixes (backups `peach_ce.c.r12`, `peach_scan.c.r12`, lines tagged `owner 0.12.0.1`):
- Peach lists HW modes **0 (SINGLE) and 5 (DBS_OR_SBS)**, no mode 1, so `caps.Dbs` was false and 0.12.0.0 stopped at
  `scan-hw-mode` with STATUS_NOT_SUPPORTED. Now Dbs = any of mode 1/4/5 (ath12k sends DBS for `single_pdev_only`);
  stream caps taken from mode 1/4/5 MAC/PHY entries. Firmware answered SET_HW_MODE: status 0, mode 1.
- The REG_CHAN_LIST_CC_EXT event (0x3a003, fixed TLV 0x3aa len 312) carries its rules as **tag 0x260 len 16** (20-byte
  stride), not 0x3a9, so both events were counted malformed. Now accepted. Content: alpha2 "US", country 840, domain
  0x2100ea, dfs 1, 1 x 2 GHz rule (2402-2472, bw 40, 30 dBm, gain 6) + 6 x 5 GHz rules, 19 rules incl. 6 GHz.

Run 0.12.0.1, mode 8: `ScanHwStatus=0`, `ScanHwMode=1`, `ScanAlpha2=US`, `ScanChannelCount=39` (21 active, 18
passive), `ScanStarted=1`, foreign-channel events (2412 ... 5745 MHz, `ScanForeignChannels=2`, 3 transitions),
then **`ScanMgmtSeen=0`** (no management RX event at all) and the firmware asserted:
`cmnos_assert_patched.c:604 Asserted in:0x1ef28a4:0x1ef5730, line#3356` (MHISTATUS 0xFF05, EE 3, RDDM saved:
`..\..\live\wifi_mode8\rddm.bin`, read-only). `ScanPhase=scan-in-progress`, `ScanNtStatus=0xC0000186`,
`WmiLastEvent=0x3001` (scan event).

## Diagnosis to confirm
The driver connects the HTT service (ep 1) but **never sends any HTT message**: no `HTT_H2T_MSG_TYPE_VERSION_REQ`,
no `SRING_SETUP` for the RXDMA refill/buf rings, RX monitor/status rings or the REO/WBM rings the firmware expects,
no `RX_RING_SELECTION_CFG` (rx filter), no PPDU stats config. ath12k does all of this in `ath12k_dp_htt_setup` /
`ath12k_dp_rx_htt_setup` / `ath12k_dp_tx_htt_srng_setup` before the first scan (see `build\linux-ref\wifi7-dp*.c`,
`dp.c`, `wifi7-hal_qcc2072.c`, `wifi7-hal_wcn7850.c`). With no RX buffers posted the MAC has nowhere to put received
beacons; that matches both "no mgmt RX" and the assert.

## Tasks
1. HTT version request/response on ep 1 (log the version), then the minimum HTT SRING_SETUP set ath12k uses for
   WCN7850/Peach v2 (refill ring with posted RX buffers, rxdma buf/err/status rings as required, REO dest/exception
   if needed), and the RX ring selection config/filter so management frames are delivered (to WMI MGMT_RX or to a host
   RX ring; parse whichever path the firmware uses). Keep it polled on the single MSI; keep the retained-DMA rules.
2. Verify the remaining pre-scan WMI steps ath12k performs that we may skip (pdev set regdomain/channel list
   acknowledgement, `WMI_PDEV_SET_PARAM`s, vdev start not needed for scan?) and explain the assert if you can from
   the dump (strings near 0x1ef28a4, line 3356).
3. Mode 8 stays the test; add counters for HTT messages sent/received, rings set up, RX buffers posted/consumed.
4. Same bar: `build.sh` + `Package.ps1`, version 0.13.0.0, TEST.md, PLAN.md, then create `wifi\drv\done13` last.
