# Round 14: the first scan works. Only 6 frames, all 2.4 GHz. Get full RX (refill/reuse) and 5 GHz results.

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone (no ssh/adb/fastboot/EDL, never
contact the phone's address), publish nothing, do not delete `*.r*` backups, keep every line tagged `owner`.
Do NOT write real SSIDs/BSSIDs from the phone into any file (neighbours' networks; the docs are published).
Finish by creating `wifi\drv\done14` (last step, also if blocked).

## Verified on the phone, 2026-12-01 19:01 (your 0.13.0.0, mode 8, first run, unchanged)
- HTT v3.0x88 (`HttVersionWord 0x38800`), `HttSetupStatus=0`, `HttRingsSent=6`, `HttFiltersSent=2`,
  `HttPpduConfigsSent=2`, `HttTxCount=0xb`, `HttRxCount=2`, `HttLastRx=0x30`, `HttPpduIndications=0`,
  `HttMgmtMirrorEffective=0`.
- Scan: 39 channels (21 active, 18 passive), `ScanForeignChannels=0x27` (all visited), 0x29 transitions, 0x60 scan
  events, **`ScanPhase=scan-complete`**, terminal event 2, reason 0, vdev deleted, firmware healthy (0x201, no RDDM).
- **`ScanMgmtSeen=6`, `ScanMgmtBss=6`, `ScanBssCount=5`**: 5 real APs parsed correctly (SSID, RSSI -29..-84 dBm,
  WPA/WPA2/WPA3 flags), all on 2427-2457 MHz. **No 5 GHz BSS** although 5 GHz APs are present (the owner's router is
  dual-band with WPA2/WPA3, -29 dBm on 2.4 GHz). Several 2.4 GHz neighbours seen on Android are missing too.
- `HttRxStats` (first words): `0x800, 0x800, 0x7fe, 0...`; `HttRxRings` raw is in the owner's capture (ring 0xa0 ...).
- `ScanWmiEvents` shows many events with id 0x1d011 (17 d0 01 00, length 0x5a8/0x5cc/0x5b0/0x5c4): find what these are
  (beacon/probe forwarding? offload scan results? mgmt rx variant?) and parse them if they carry frames.

## Tasks
1. Explain why only 6 frames arrived: RX buffer refill/reuse (are consumed buffers returned to the refill ring, is the
   head/tail pointer updated, is the REO/WBM release path drained?), which path the 6 came on (WMI MGMT_RX vs REO), and
   whether the 0x1d011 events are the missing beacons. Fix it so a scan delivers every received beacon/probe response.
2. Make the scan hit 5 GHz: dwell times (ath12k defaults: active 50 ms, passive 110 ms, 2 probes), probe on non-DFS
   5 GHz with wildcard SSID, check the channel list flags (5 GHz `ScanActiveChannels` vs passive) and the scan's
   `scan_ctrl_flags`/band settings. Optional switch `ScanRepeat` (N scans back to back, default 1) to test stability.
3. Counters: frames per band, per path, buffers posted/consumed/refilled, ring overruns.
4. Same bar: `build.sh` + `Package.ps1`, version 0.14.0.0, TEST.md (good-run interpretation), PLAN.md, then create
   `wifi\drv\done14` last.
