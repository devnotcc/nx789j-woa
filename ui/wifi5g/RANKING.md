# Step 2: Firmware Log Analysis & Candidate Ranking for 5 GHz RX

## 1. Firmware Log Evidence (`live/wifi_mode8/m17/g6.dec` + `wifi/fw/peach/Data20.msc`)

In `g6.dec` (mode 8, DBS `hw_mode=5`, country US):
1. **5 GHz PHY (`phyId=1`) never loads INI / cal on channel switch**:
   - Line 373–374 (`phyId=0`, 2412 MHz): `ResetPhyInputCommon: ... conc 2 isSBS 0 ... loadIniMask 0x0 BDF/Board_ID = 0x0`, followed by Line 380: `phyrf_reset_IsChannelSwitchFCS: Scan FCS failed, phyId=0, doScanCalFcsFlag=1, doCalTPC=0, reloadIni=1`.
   - Line 375–376 (`phyId=1`, 5885 MHz): `ResetPhyInputCommon: ... conc 2 isSBS 0 ... loadIniMask 0x0 BDF/Board_ID = 0x0`, followed by Line 404: `phyrf_reset_IsChannelSwitchFCS: Scan FCS failed, phyId=1, doScanCalFcsFlag=1, doCalTPC=0, reloadIni=0`.
   - Notice `isSBS 0` even though `final_hw_mode=5` (`DBS_OR_SBS`).
2. **Coex / WMAC1 disabled**:
   - Line 371–372: `WLAN_COEX_CXC_TLV: PAUSE:1, WMAC1_DIS:1, WMAC2_DIS:0, R0_CTRL:0x12000085`.
   - Line 356–363 & 413–418: `COEX_SYS_MON_UWB: uwb_on(0) uwb_pmh(0) uwb_active(0) uwb_bdf(4)`, `COEX_SYS_UPDATE_UWB: ReturnStatus(10)`, `WAL_COEX_MNGR: Error(0x80) mac_bm(1) ... UwbSystemUpdateResult(10)` (note `mac_bm(1)` fails UWB update with status 10, while `mac_bm(2)` returns 0).
3. **CTL rules missing (`regDmn = 0`)**:
   - Line 381–392: 12x `CTL_ENGINE: Rule NOT FOUND! found_rule = 0, regDmn = 0` because `nxpeach` does not send `WMI_PDEV_SEND_CTL_INFO` (`0x4001`) by default (`WmiRegDomainReplay=0`). (Already partially tested in Round 17; `TpcDebugPerPacket` still showed TX power `0x4646` / `0x3838` going out on `phyId=1`, so TX works while RX is deaf).

---

## 2. Ranked Candidates (from `qca_cld3_peach_v2.ko` + `etc_WCNSS_qcom_cfg.ini`)

### Rank 1 (`W5Sbs`): `WMI_FEATURE_SET_CMDID` (`0x404d`) + `WMI_PDEV_SET_HW_MODE_CMDID` (`0x401e`) SBS/DBS mode `5`
- **Why #1**: In `g6.dec`, `ResetPhyInputCommon` logs `isSBS 0` and `phyId=1` has `reloadIni=0`. In stock Android (`ref/peach_v2/etc_WCNSS_qcom_cfg.ini:254`), `enable_sbs=1` is explicitly enabled.
- **Exact mechanism in `qca_cld3_peach_v2.ko`**:
  - `wma_rx_ready_event` (`0x3b17e4..0x3b1a3c`) calls `policy_mgr_get_sbs_cfg` (`0x17b168`), sets `sbs = 2` when `enable_sbs=1`, and sends **`WMI_FEATURE_SET_CMDID` (`0x404d`)** via `feature_set_cmd_send_tlv` (`0x14795c..0x1480ac`):
    - Total 32 bytes: `[0] = 0x04560000` (`WMITLV_TAG_STRUC_wmi_feature_set_cmd_fixed_param`, len 0), `[1] = 0x00100018` (`WMI_TAG_ARRAY_UINT32`, len 24 = 6 dwords), `[2..7]` = 6-dword feature bitmask where `feature_mask[0]` bit `5` (`0x20`) = SBS enabled (`enable_sbs=1`, `0x1479d8..0x147a04`).
  - `peach_scan.c:1158` currently sends `WMI_PDEV_SET_HW_MODE_CMDID` (`0x401e`) with `hw_mode_index = 1` (`DBS`), whereas Peach v2 advertises `0` (`SINGLE`) and `5` (`DBS_OR_SBS`). Allowing `hw_mode_index = 5` (`DBS_OR_SBS`) alongside `0x404d` aligns host HW mode with firmware's `DBS_OR_SBS` capability.

### Rank 2 (`W5DualMacCfg`): `WMI_PDEV_SET_DUAL_MAC_CONFIG_CMDID` (`0x401f`)
- **Why #2**: `nxpeach` **never sends `0x401f`**. In stock Android, `wlan_hdd_update_dbs_scan_and_fw_mode_config` (`0x242fe0`) -> `sme_soc_set_dual_mac_config` -> `wma_send_pdev_set_dual_mac_config` (`0x3b5b5c`) -> `send_pdev_set_dual_mac_config_cmd_tlv` (`0x598020`) sends `0x401f` right at adapter start!
- **Exact mechanism in `qca_cld3_peach_v2.ko`**:
  - `send_pdev_set_dual_mac_config_cmd_tlv` (`0x598020`): 16 bytes:
    - `[0] = (0x204 << 16) | 12` (`WMITLV_TAG_STRUC_wmi_pdev_set_dual_mac_config_cmd_fixed_param`, len 12)
    - `[1] = 0xff` (`pdev_id = WMI_PDEV_ID_SOC`)
    - `[2] = concurrent_scan_config_bits` (from `policy_mgr_init_dbs_config` @ `0x1663f8` + `policy_mgr_get_updated_scan_config` @ `0x156080`: top bits `0xE0000000` / `0xF8000000` masked by FW `dbs_hw_modes` cap)
    - `[3] = fw_mode_config_bits` (from `policy_mgr_init_dbs_config` @ `0x1663fc` + `policy_mgr_init_sbs_fw_config` @ `0x166444` + `policy_mgr_get_updated_fw_mode_config` @ `0x156174`: bit 31 `0x80000000` DBS enable + bit 30 `0x40000000` agile DFS + **bit 26 `0x04000000` SBS FW config** when `enable_sbs=1`).
  - Without `0x401f`, firmware never receives the host's dual-MAC / SBS / concurrent-scan policy enablement.

### Rank 3 (`W5InitFlags`): `WMI_INIT_CMDID` (`0x1`) `HostServiceFlags` & `Flags2` + `gNumVdevs=5`
- **Why #3**: `init_cmd_send_tlv` (`0x13c2a4`) sets `HostServiceFlags` (`[x28, #308]`) bits `1` (`0x2`) and `5` (`0x20`) unconditionally (`0x13c774`, `0x13c824`), plus `6` (`0x40`), `12` (`0x1000`), `17` (`0x20000`) when supported, and `Flags2` (`[x28, #304]`) bits `6, 7, 14, 16, 17, 18`. `nxpeach` (`peach_ce.c:1127-1129`) only sets `HostServiceFlags = (1 << 4)` (if `RegCcExt`) and `Flags2 = (1 << 9) | ((peerMetaVer & 3) << 4)`.
- Also `ref/peach_v2/etc_WCNSS_qcom_cfg.ini:38` sets `gNumVdevs=5` (vs `nxpeach`'s `4`).
- **Why Coex/UWB & Chainmask are lower**: `TpcDebugPerPacket` in `g6.dec` shows `txCM 0x3 rxCM 0x3` and `phyId=1` already transmits probes; `UwbSystemUpdateResult(10)` is a platform UWB coex query where `mac_bm(2)` already succeeded (`Error(0x0)`), and `WmiCoexBtcMode` is already in `nxpeach`.
