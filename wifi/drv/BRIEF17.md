# Round 17: firmware log decoded. 5 GHz: probes go out, the receiver hears nothing. Find the missing host step.

Same rules as `BRIEF16.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing, never write real
SSIDs/BSSIDs into files, keep `owner` lines and `*.r*` backups. Finish by creating `wifi\drv\done17` last.

## Owner changes since your 0.16.0.0 (current source = base, backups `peach_scan.c.r16`, `.r16d`)
- 0.16.0.1-0.16.0.3: diag records keep raw args (hex) for every message; 400 slots; the FIRST records are kept.
- 0.16.0.4/0.16.0.5: noisy ids skipped (TPC/PM/ADT, regdb rules, SCAN_SET_CHAN_LIST, wmi_svc, coex GPM, lpldbg, spm,
  vc_aggr; counted in `ScanDiagSkipped`); registry `ScanDiagStart` = skip the first N records per bank (window into a
  later part of the scan); `ScanDiagSeen0/1` = records seen per bank (0x2062 = 8290 per scan).
- Decoder: `wifi\fw\peach\Data20.msc` (lines `id,fmt,[ file : line ] message`) applied to the `ScanDiagText` args.

## Verified on the phone, 2026-12-02 19:35-20:00 (0.16.0.3 .. 0.16.0.5, mode 8, DBS, mirror 0)
| Run | WMI MGMT_RX | BSS | 5 GHz |
|---|---|---|---|
| default (no country) | 9 | 6 | 0 |
| `ScanCountry=0x5355` ("US", WMI_SET_INIT_COUNTRY, fw: `REGDB set init country cc_type=0 cc_value=5355`, RegDmn 234) | 8 / 13 / 10 / 8 / 10 | 5 / 8 / 5 | 0 |
`MgmtSeen == FramesByBand` total: the firmware never sends a 5 GHz MGMT_RX event (no host-side drop).

### What the firmware log shows (decoded, identity-free)
1. Channel list accepted (2.4: `ch_info=0x20001 reg_info_1=0x3c3c00 reg_info_2=0x3c0c`; 5180-5240 active; DFS passive).
   Scan: 39 channels, `dtime_act=60 dtime_pas=60`, `actv_time_5g=50`, policy DBS async, `dbsmgr_set_hw_mode final_hw_mode=5`.
2. On a 5 GHz dwell (5200): PHY reset OK (`phyId 0 mhz 5200 txCM 0x3 rxCM 0x3 conc 3 isSBS 1 pwrMask 0x2`), FCS
   successful, RxDCO cal from cache RC=1, `SCANTPC scan freq=5200 scan pwr=[93,90]`, `TpcDebugPerPacket ... ctl/reg/sar/final
   pwr 0x4444`, rx filter `0xa902417`, `SCAN_SM_FOREIGN_CH actual_probe_delay=5`. **CCA counters for that MAC:
   `txFrameUsec` rises 13366 -> 13449 -> 13532 (probes are transmitted), `rxFrameUsec` stays 36853, `rxClearUsec` tiny
   (43..374)** although several 5 GHz APs are at close range (Android on the same phone sees them strongly).
   Same picture at 5560 and 5805. On 2.4 GHz `rxFrameUsec` does move (5580 -> 5601 -> 5631) but only a little.
3. Every boot: `ResetPhyInputCommon ... BDF/Board_ID = 0x0`; `CTL_ENGINE: Populate CTL Power for Scan` followed by
   **12 x `CTL_ENGINE: Rule NOT FOUND! found_rule = 0, regDmn = 0`** (also with country US set).
4. `pkdet_enable :: cal data failed sanity so disabled instead`, `PDL_CAL_FUNC phyPkDetCal RC=0x1`,
   `Scan FCS failed ... doScanCalFcsFlag=1 reloadIni=1` (first channel only).
5. Coex: `WAL_COEX_MNGR: Error(0x80) mac_bm(1|3) ... UwbSystemUpdateResult(10)`, `COEX_SYS_MON_UWB uwb_bdf(4)`,
   `COEX_SYS_UPDATE_UWB ReturnStatus(10)`, `WLAN_COEX_CXC_TLV: PAUSE:1, WMAC1_DIS:1`, `ERROR_COEX_MCI_GPM ... wsi_state(2)`.
6. `wal_rx_mgmt rx_suspend_resume_msg ... status ring flag 1, head 10, tail 0` on both pdevs, every time (head-tail 10).
7. Android (same firmware + `bdwlan.eff`, cnss2 log): `nubia_board_id 6 select : bdwlan.eff`, `Host BDF config: HW_XPA: 1
   CalDB: 0`, `CAL DB file not required as per BDF`, regdb.bin loaded first. Device tree `qcom,cnss-peach`: supplies
   ant-share L6K 1.8 V (we vote it on, mode 7), RFA1 S3G, RFA2 S7I, DIG S5F, AON S4D, IO L3F, IO12 L2F; GPIOs wlan-en 16,
   sw-ctrl 18/19, host/dev SOL 202/203, bt-en; `qcom,wlan-cbc-enabled`; `qcom,same-dt-multi-dev`.

8. Owner 0.16.0.6 added `QmiHostCapMlo` (host cap TLVs 0x21-0x26 as cnss2 sends for Peach: mlo_capable 1, chip 0,
   group 0, 32 peers, 1 chip, 2 local links id 0/1). Accepted by the firmware, **no change** (8 frames, 2.4 GHz only,
   `WMAC1_DIS:1` and the CTL errors unchanged). Keep the switch, default 0.

## Reading
The 5 GHz receive chain is deaf (no rx frame time at all) while TX works. That points at RF front-end / antenna path
configuration that Android's host stack performs and we do not: e.g. cnss2 QMI `WLFW_ANTENNA_SWITCH` / `ANTENNA_GRANT`
(WLAN/LTE antenna sharing), the `HW_XPA` host BDF config, QMI `WLAN_INI` / host cap feature bits, cold-boot calibration
(`WLFW_WLAN_MODE` calibration pass + CalDB upload), WMI coex config (`WMI_COEX_CONFIG_CMDID`, UWB/LTE coex), board id
0x0 vs Android's 6, `WMI_PDEV_SET_PARAM` items from qcacld's ini (`gEnableAntennaDiversity`, `gSetTxChainmask1x1`,
`gEnable5gEBT`, xLNA/xPA bits), or a regulatory CTL that leaves the receiver off.

## Tasks
1. From the cnss2 (msm-6.x `drivers/net/wireless/cnss2/qmi.c`, `main.c`, `bus.c`, `pci.c`) and qcacld/qca-wifi-host-cmn
   sources you can reason about, list every QMI WLFW request and WMI command Android sends between `FW_READY` and the
   first scan that we do not send (see `peach_wlfw.c`, `peach_ce.c`, `peach_scan.c`). Especially: host cap TLVs
   (`feature_list`, `cal_done`, `num_wlan_clients`, `gpio info`, `wlan_enable_delay`, `ddr_range`, `HW_XPA`/`xpa`),
   antenna switch/grant, `WLAN_INI`, cold-boot cal, `BDF_DNLD` type/board id, `WMI_COEX_CONFIG`, ant-sharing pdev params.
2. Implement the plausible ones behind registry switches (default off unless proven), with counters/status in the
   registry: e.g. `QmiAntennaGrant` (value = grant bitmap), `QmiAntennaSwitch`, `QmiHostCapXpa`, `QmiColdBootCal`,
   `WmiCoexDisableUwb`, `QmiBoardIdOverride` (e.g. 6). Log the firmware's response codes.
3. Explain `CTL_ENGINE: Rule NOT FOUND ... regDmn = 0` and `BDF/Board_ID = 0x0` if you can (which host input sets
   them), and whether either can mute RX.
4. Same bar: version 0.17.0.0, build + package, TEST.md (a test matrix: one switch per run), PLAN.md, then `done17`.
