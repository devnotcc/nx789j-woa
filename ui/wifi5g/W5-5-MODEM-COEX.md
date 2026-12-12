# W5-5 Step 2: RFFE/MIPI-RFFE, QLINK, CXM/WCI2, and Modem Coex Investigation

---

## 1. Device Tree (`dt\live.dts`, `dt\dtbo_01.dts`)

1. **No `cxm`, `wci2`, `qlink`, or `rffe` DT nodes**:
   - Searching `dt\live.dts` and `dt\dtbo_01.dts` for `cxm`, `wci2`, `qlink`, `rffe` yields zero matches.
   - `qcom,cnss-peach@b0000000` (`dt\live.dts:39794-39845`) has only:
     - `vdd-wlan-ant-share-supply = <0x433>;` (`L6K`, `1.8V`, `dt\live.dts:39805-39806`) — already voted 1800 mV mode 7 by `tools\usbhost` (`RESULTS.md:118`).
     - `qcom,sw-ctrl-gpio = <0x26 0x12 0x00>;` (TLMM GPIO 18) and `qcom,wlan-sw-ctrl-gpio = <0x26 0x13 0x00>;` (TLMM GPIO 19), with `pinctrl-names = "wlan_en_active\0wlan_en_sleep\0sw_ctrl\0sw_ctrl_wl_cx\0sol_default";` (`dt\live.dts:39833-39841`; `cnss_wlan_sw_ctrl` `function = "wcn_sw_ctrl"` at `6880-6886`, `cnss_wlan_sw_ctrl_wl_cx` `function = "wcn_sw"` at `6889-6896`) — already tested via `TlmmWcnMux=3` (`RESULTS.md:116-117`).
   - `bt_peach` (`dt\live.dts:40035-40056`) shares `L6K` (`qcom,bt-ant-ldo-supply`) and GPIO 18 (`qcom,bt-sw-ctrl-gpio`), and uses PM8550VE SID5 GPIO3 (`qcom,bt-reset-gpio = <0x6ba 0x03 0x00>`, already tested high via `BtEnPhase 9`, `RESULTS.md:85-90`).
   - MPSS memory/glink nodes exist (`mpss_region@8ba00000` at `dt\live.dts:476`, `qcom,glink-label = "mpss"` at `dt\live.dts:12933`): Android boots MPSS; Windows does not.

---

## 2. Host Drivers (`cnss2.ko`, `qca_cld3_peach_v2.ko`, `etc_WCNSS_qcom_cfg.ini`)

1. **`cnss2.ko` Modem COEX QMI Service (`0x22`)**:
   - `cnss_probe` (`0x9540`) unconditionally calls `cnss_register_coex_service` (`0x2dcc4`), which calls `qmi_handle_init` (`0x2dcf0`) and `qmi_add_lookup(qmi, 0x22, 1, 0)` (`0x2dcfc..0x2dd08`) for the MPSS COEX QMI service (`0x22`).
   - When MPSS advertises service `0x22`, `coex_new_server` (`0x2fce4`) connects (`kernel_connect` at `0x2fd94`) and sets bit `13` (`0x2000`) in `plat_priv->coex_state` (`0x2fdac` / `0x2fe9c`).
   - In `cnss_driver_event_work` (`0xc590..0xc8d0`), if bit `13` is set (`tbz w8, #0xd, 0xc5ac` at `0xc59c`), `cnss2.ko` proxies WLFW antenna switch/grant requests to MPSS via `coex_antenna_switch_to_wlan_send_sync_msg` (`0xc5a4`) -> `cnss_wlfw_antenna_grant_send_sync` (`0xc5b0`), and `coex_antenna_switch_to_mdm_send_sync_msg` (`0xc80c`) -> `cnss_wlfw_antenna_switch_send_sync` (`0xc8c8`).
   - **However**, on Windows `QmiAntennaSwitch=1` returned `fw result 1 error 0x5e NOT_SUPPORTED` (`RESULTS.md:120`), showing WCN7880 firmware with `bdwlan.eff` does not use QMI-based antenna switching.

2. **`qca_cld3_peach_v2.ko` & `etc_WCNSS_qcom_cfg.ini`**:
   - `qca_cld3_peach_v2.ko` has `wmi_unified_send_coex_config_cmd` (`0x1249d8`), `wmi_unified_send_mws_coex_req_cmd` (`0x125444`), and `send_coex_config_cmd_tlv` (`0x13d484`).
   - `ui\wifi5g\ref\peach_v2\etc_WCNSS_qcom_cfg.ini` has no FEM, RFFE, xLNA, WCI2, or MWS coex keys (only `gNeighborScanTimerPeriod=200` at line 15, `gChannelBondingMode5GHz=1` at line 19).

---

## 3. Firmware Strings & Windows Mode 8 Diag Logs (`Data20.msc`, `live\wifi_mode8\`)

1. **5 GHz External FEM over MIPI-RFFE (`phyFem.c`, `phy_dev_fdmtCombCal.c`, `phy_dev_TPCcal.c`)**:
   - `wifi\fw\peach\Data20.msc`:
     - `20587`: `phyProgFemCtrl prod_5g_ch01: 0x%x, ext_prod_id_5g_ch01: 0x%x, rev_id_5g_ch01: 0x%x`
     - `20588`: `phyProgFemCtrl prod_5g_ch23: 0x%x, ext_prod_id_5g_ch23: 0x%x, rev_id_5g_ch23: 0x%x`
     - `20592`: `phyProgFemCtrl g_initial_RFFE_fem 2g: %d, 5g ch0/1: %d, 5g ch2/3: %d`
     - `20593`: `xfemEnable %d bandCode %d, RFFE2G_check_1093 %d, g_rffe5g01 %d g_rffe5g23 %d`
     - `20622`/`20636`: `Rf360InitMipi` / `SetMode: RFA_RFFE_M_RFFE_CFG = 0x%x`
     - `20645..20647`: `Load 5G QXM1096 v1 Tx Ini` / `v2` / `Load 5G QXM1086 Tx Ini`
     - `18599..18602`: `XFEM_STATE_5G_CH0..3 = 0x%x`
   - **Gap**: None of IDs `20587..20593` or `18599..18602` were captured in Windows mode 8 diag logs (400-slot cap). If the external 5 GHz FEM (`QXM1096`/`QXM1086` on MIPI-RFFE) is unpowered (missing rail/enable) or fails RFFE probe on Windows, 2.4 GHz can work normally while 5 GHz is completely RX-deaf.

2. **WCI2 / MWS (Modem-WLAN Coex) & Antenna Sharing (`wal_coex_wci2.c`, `wal_coex_mws.c`, `wal_ant_share.c`, `wal_soc_dev.c`)**:
   - Observed in Windows mode 8 diag (`live\wifi_mode8\diag16e.dec:9-12`):
     - `2535`: `HDS ADT AdtCxmInitWci2`
     - `2539`: `HDS ADT AdtCxmWci2Status`
     - `21460`: `COEX_MWS_WCI2_INIT: [1] state[2>1] event=4 [error_code|retry]=0x0 ticks=5700 [rx_depth|tx_depth]=0x0 flags=0x0`
   - Observed in `live\wifi_mode8\diag16c.dec:268`:
     - `21324`: `COEX_MWS_QMI_DUMP: 200010b,10002001,7010003,7e98dda0,0,0,0,0`
   - Additional `Data20.msc` messages not yet checked on Windows:
     - `21202`: `COEX_MWS_INIT: AntShare BDF Flags = 0x%x` (`wal_coex_init.c:543`)
     - `21376`/`21379`: `Modem is considered offline by WLAN now` / `no response to Active conflict req` (`wal_coex_mws.c:293, 661`)
     - `21640..21642`: `ant switch: gpio(%u) set(%u) chain(%u)` / `ant switch error` (`wal_soc_dev.c:4165..4204`)
     - `21656..21667`: `COEX_MWS_ANT_DIVERSITY` (`AntShState`, `PA_UNMUTE on PwrOnTimer because AntShState is SWITCH_ON_WLAN`) (`wal_ant_share.c:125..1034`, `wal_ant_share_sm.c:1771..1794`)
   - Note: `diag16e.dec:17` shows `RESMGR_CHMMGR_DB_UPDATE: mac = 0, band = 1, tx_chm = 0x3, rx_chm = 0x3 RX_NSS = 2`, so MAC/BB chainmask for 5 GHz is `0x3`, not `0x0`. However, an RF-level antenna switch GPIO (`21640`) or `AntShState` (`21656`) or WCI2/CXM hardware pin state could still disconnect the 5 GHz antenna path if MPSS/coex is required.

3. **Other Band-Specific / Calibration Differences**:
   - `live\wifi_mode8\diag_m8cal.dec:316-323, 444-448`: `calStatus check failed` (`19845`), `DCOC search failed and apply golden value` (`19841`), and `pkdet_enable :: cal data failed sanity so disabled instead` (`19853`) occur even with cold-boot cal reused (`RESULTS.md:74-75`).
   - `Data20.msc` `20779` (`rfaConfig.c:3122`): `Aux 5G synth config: Synth status check Failed!!! Continuing with LP synth programming for Aux` — not yet checked on Windows.
