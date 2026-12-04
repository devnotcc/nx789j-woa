# Round 12: WMI READY reached. Next: one station vdev and a first passive/active scan, results in the registry

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone (no ssh/adb/fastboot/EDL, never
contact the phone's address), publish nothing, do not delete the `*.r3`..`*.r8` backups, keep every line tagged
`owner`. The owner's other agent runs every test. Finish by creating `wifi\drv\done12` (last step, also if blocked).

## Verified on the phone, 2026-12-01 17:17 (0.11.0.0, mode 7, first run)
Round 11 was written by Gemini (Antigravity), which ran out of usage before the docs; the owner's agent built and
tested it unchanged. Result: SERVICE_READY + EXT + EXT2, DP common/pdev rings published (CMEM 0x113000, last reg
0xa38858), WMI_INIT sent, **WMI READY, `WmiInitStatus=0`**, MAC `00:03:7f:xx:xx:xx` (1 extra MAC), `WmiNumPhys=2`,
`WmiNumHwModes=2`, RF chains 2, regdb 0x2f, no host memory requested, 10 WMI events (last id 0x1d021),
`WmiPhase=wmi-ready`, firmware healthy (MHISTATUS 0x201, no RDDM). See `done11`, `TEST.md` round 11.

## Tasks
1. Look at the 10 WMI events received (ids, including 0x1d021) and handle/log the ones that matter after READY
   (regulatory channel list / country, pdev events). Report the regulatory domain and the channel list.
2. New `ImsiMode=8` (keep 7 as is) that continues after WMI READY, following Linux ath12k for WCN7850/Peach:
   the minimum post-READY setup (pdev params / hw mode select / regdomain as ath12k does for a single STA),
   **WMI_VDEV_CREATE** (one STA vdev on the verified MAC/pdev), and **WMI_START_SCAN** over the 2.4 + 5 GHz channels
   the firmware allows (passive on DFS, active elsewhere with a wildcard SSID probe), bounded (e.g. 10 s).
3. Receive the results without the full RX data path if possible: beacons/probe responses via the WMI management RX
   event (ath12k `ath12k_mgmt_rx_event`), or the minimum RX ring needed if the firmware insists on delivering them
   over a DP ring. Parse BSSID, SSID, channel/frequency, RSSI, capability and security (RSN/WPA IEs). Log scan events
   (started/channel/completed reason) and up to ~32 unique BSS entries to the registry (`ScanBss` binary + a readable
   `ScanList` REG_MULTI_SZ like `aa:bb:cc:dd:ee:ff  2437  -55  WPA2  MySSID`), plus counters.
4. Clean stop: WMI_STOP_SCAN on timeout, VDEV_DELETE, keep the retained-DMA rules on any error.
5. Same bar: `build.sh` + `Package.ps1`, version 0.12.0.0, TEST.md runbook + interpretation (what a good run looks
   like), PLAN.md, update `DATA-PATH.md` with what the WiFiCx scan task now needs, then create `wifi\drv\done12` last.
