# Stock Android (`qca_cld3_peach_v2.ko` + `cnss2.ko`) vs `nxpeach` Startup Sequence

> **Scope**: Static reverse engineering of `ref/qca_cld3_peach_v2.ko`, `ref/cnss2.ko`, and `ref/peach_v2/etc_WCNSS_qcom_cfg.ini` compared against `ui/wifi/nxpeach/` (mode 11).

---

## 1. Key INI Settings (`ref/peach_v2/etc_WCNSS_qcom_cfg.ini`) -> Host Config -> WMI

| INI Key | Stock `peach_v2` Value | Target / Effect in `qca_cld3_peach_v2.ko` |
|---|---|---|
| `gDualMacFeatureDisable` | `0` | `policy_mgr_set_dual_mac_feature` (`0x160cec`) -> `policy_mgr_is_dual_mac_disabled_in_ini` (`0x156224`) returns `0` (DBS enabled). Enables DBS/SBS scan & FW mode bits in `WMI_PDEV_SET_DUAL_MAC_CONFIG_CMDID` (`0x401f`). |
| `enable_sbs` | `1` (line 254; `#enable_sbs=0` commented out) | `policy_mgr_get_sbs_cfg` (`0x17b168`), `policy_mgr_init_sbs_fw_config` (`0x166444`) -> sets bit 26 of `fw_mode_config_bits` and SBS feature bit in `WMI_FEATURE_SET_CMDID` (`0x404d`). |
| `gEnable2x2` | `1` | Enables 2x2 chainmask configuration in `hdd_set_fw_params` (`0x242bf0`) / `wlan_mlme_configure_chain_mask` (`0x1b26a4`). |
| `gSetTxChainmask1x1` / `gSetRxChainmask1x1` | `1` / `1` | `hdd_configure_chain_mask` (`0x24b134`) -> `wlan_mlme_configure_chain_mask` (`0x1b26a4`) -> `wma_send_multi_pdev_vdev_set_params` (`0x3a19cc`) -> `WMI_PDEV_MULTIPLE_PARAM_CMDID` (`0x4003` / multi-param) with param IDs `0x48` (`72`), `0x49` (`73`), `1` (`TX_CHAIN_MASK`), `2` (`RX_CHAIN_MASK`). |
| `gNumVdevs` | `5` | `wmi_resource_config.num_vdevs` in `WMI_INIT_CMDID` (`0x1`). (`nxpeach` uses `4`). |
| `mlo_support_link_num` | `3` | `init_deinit_prepare_send_init_cmd` (`0x9376c`) / `wmi_service_enabled(289)` -> MLO link & peer metadata config. |
| `gChannelBondingMode5GHz` | `1` | `csr_set_global_cfgs` (`0x373ca8`) -> `ucfg_mlme_set_channel_bonding_5ghz` (`0x1bddc4`). |
| `gEnableDFSMasterCap`, `gAllowDFSChannelRoam`, `g_sta_sap_scc_on_dfs_chan` | `1`, `1`, `2` | `wma_rx_ready_event` -> `wmi_unified_dfs_phyerr_offload_en_cmd` (`0x124ba0`) + regulatory DFS handling. |
| `gindoor_channel_support` | `1` | Regulatory indoor 5/6 GHz channel enablement. |

---

## 2. Side-by-Side Startup Sequence (QMI `FW_READY` -> First Scan)

| Stage | Stock Android (`cnss2.ko` + `qca_cld3_peach_v2.ko`) | `nxpeach` (`ui/wifi/nxpeach/`, mode 11) |
|---|---|---|
| **1. QMI `WLFW_HOST_CAP_REQ` (`0x34`)** | `cnss_wlfw_host_cap_send` (`cnss2.ko`): host cap TLVs incl. MLO / feature list / `num_wlan_clients` / DDR range. | `peach_wlfw.c`: basic host cap + optional `QmiHostCapMlo` (default off; tested with no 5 GHz change). |
| **2. QMI `WLFW_WLAN_CFG_REQ` (`0x23`) + `WLAN_MODE` (`0x22`)** | `cnss_wlan_enable` (`0x3c98`) -> `cnss_wlfw_wlan_cfg_send_sync` (`0x28d84`) + `cnss_wlfw_wlan_mode_send_sync` (`0x2882c`, mission mode). | `peach_wlfw.c`: sends `WlfwWlanCfg` + `WlfwWlanMode`. |
| **3. QMI `WLFW_INI_REQ` (`0x2f`)** | `cnss_set_fw_log_mode` (`0x4350`) -> `cnss_wlfw_ini_send_sync` (`0x29c68`) (internal/external FW log mode). | Not sent by default (only optional debug). |
| **4. HTC Connect** | `wma_pre_start` (`0x3ad860`) -> `wmi_unified_connect_htc_service` (`0x129228`) + `wmi_diag_connect_pdev_htc_service` (`0x129418`). | `PeachWmiBoot` (`peach_ce.c:1544-1556`): connects `HtcHtt` + `HtcWmi`, sends `HtcSetupEx`. |
| **5. `WMI_SERVICE_READY_EVENTID` (`0x1`) + `EXT` (`0x4009`) + `EXT2` (`0x4022`)** | `wma_rx_service_ready_event` (`0x3af3c8`) -> `wma_rx_service_ready_ext_event` (`0x3b07cc`) -> `wma_rx_service_ready_ext2_event` (`0x3b0460`) -> `wma_update_hw_mode_config` (`0x3b053c`) -> `policy_mgr_init_dbs_config` (`0x166378`) + `policy_mgr_init_sbs_fw_config` (`0x166444`) + `policy_mgr_set_dual_mac_feature` (`0x160cec`). | `peach_ce.c`: parses `ServiceBitmap`, `MemReqs`, `HwModes`, `MacPhyCaps`, `RegCaps`. Does **not** initialize DBS/SBS policy masks. |
| **6. `WMI_INIT_CMDID` (`0x1`)** | `init_deinit_prepare_send_init_cmd` (`0x9376c`) -> `wmi_unified_init_cmd_send` (`0x122b94`) -> `init_cmd_send_tlv` (`0x13c2a4`): populates `wmi_init_cmd_fixed_param` (tag `0x4a`, len `28`) + `wmi_resource_config` + `wmi_host_mem_chunks`. Sets `HostServiceFlags` bits `1, 5, 6, 12, 17` (`0x13c774..0x13c8ec`) and `Flags2` bits `4..5, 6, 7, 14, 16, 17, 18` (`0x13c7a4..0x13c900`). | `SendWmiInit` (`peach_ce.c:1073`): `Flag1 = (1<<5)|(1<<18)`, `UsePdevId = 1`, `PeerMapUnmapVersion = 1`, `Flags2 = (1<<9)|((peerMetaVer&3)<<4)`, `HostServiceFlags = (1<<4)` (if `RegCcExt`). **Missing `HostServiceFlags` bits `1, 5, 6, 12, 17` and `Flags2` bits!** |
| **7. `WMI_READY_EVENTID` (`0x2`)** | `wma_rx_ready_event` (`0x3b16c0`) -> calls `wmi_feature_set_cmd_send` (`0x125e68` -> `feature_set_cmd_send_tlv` @ `0x14795c`, **`cmd_id = 0x404d`**, TLV `0x456` / len `0x18`) carrying `policy_mgr_get_sbs_cfg` (`enable_sbs`), scan/TWT/MLME/NAN/TDLS/6G/EHT feature bits! Also calls `wmi_unified_dfs_phyerr_offload_en_cmd` (`0x124ba0`). | **Does NOT send `WMI_FEATURE_SET_CMDID` (`0x404d`)** or DFS phyerr offload! |
| **8. Initial FW / Coex / Chainmask / Dual-MAC Params** | `hdd_start_adapter` -> `hdd_set_fw_params` (`0x242bf0`) + `wlan_hdd_update_dbs_scan_and_fw_mode_config` (`0x242fe0`):<br>• `sme_send_multi_pdev_vdev_set_params`<br>• `hdd_set_dynamic_bw_param` (`WMI_PDEV_PARAM_DYNAMIC_BW = 0xa`)<br>• `hdd_configure_chain_mask` (`0x24b134`) -> `wlan_mlme_configure_chain_mask` (`0x1b26a4`) (`TX/RX_CHAIN_MASK_1SS` `0x48`/`0x49`, `TX/RX_CHAIN_MASK` `1`/`2`)<br>• `hdd_send_coex_config_params` (`0x24b184`) -> `ucfg_coex_send_multi_config` (`0x41c320`) -> `WMI_COEX_CONFIG_CMDID` (`0x29003`)<br>• `wlan_hdd_update_dbs_scan_and_fw_mode_config` (`0x242fe0`) -> `sme_soc_set_dual_mac_config` -> **`WMI_PDEV_SET_DUAL_MAC_CONFIG_CMDID` (`0x401f`)** (`send_pdev_set_dual_mac_config_cmd_tlv` @ `0x598020`)! | `PeachScanRun` (`peach_scan.c:1155`):<br>• Sends `WMI_PDEV_SET_HW_MODE_CMDID` (`0x401e`, mode `1` DBS, **NOT `4` or `5`**, and **never sends `0x401f` `WMI_PDEV_SET_DUAL_MAC_CONFIG_CMDID`**)<br>• Sends `WMI_PDEV_SET_PARAM_CMDID` `0xa` (`dynamicBw = 1`)<br>• Optional `ScanSetAntenna` (default 0)<br>• Optional `WmiCoexBtcMode` (default off) |
| **9. Regulatory & CTL Info** | `csr_ready` (`0x373b9c`) + `cds_fill_and_send_ctl_to_fw` -> `wma_send_regdomain_info_to_fw` (`0x3a6de4`) -> **`WMI_PDEV_SEND_CTL_INFO` / `send_regdomain_info_to_fw_cmd_tlv` (`0x138d58`, `cmd_id = 0x4001`)** + `WMI_PDEV_SET_PARAM` `0x4c` (`76`). | `SetCountryIfRequested` (`WMI_SET_INIT_COUNTRY_CMDID`) + optional `WmiRegDomainReplay` (`0x4001`, default off). **Does NOT send `0x4001` or pdev param `0x4c` by default!** (Explains `CTL_ENGINE: Rule NOT FOUND! found_rule = 0, regDmn = 0` in `g6.dec`). |
| **10. Scan Start** | `WMI_SCAN_CHAN_LIST_CMDID` + `WMI_START_SCAN_CMDID`. | `SendChannelList` + `SendStartScan` (`peach_scan.c:995, 1023`). |

---

## 3. Critical Divergences Found in `qca_cld3_peach_v2.ko`

1. **`WMI_PDEV_SET_DUAL_MAC_CONFIG_CMDID` (`0x401f`)** — `send_pdev_set_dual_mac_config_cmd_tlv` (`0x598020`):
   - **TLV**: `0x204`, len `12` (`pdev_id = 0xff`, `concurrent_scan_config_bits`, `fw_mode_config_bits`).
   - Android sends this at adapter start via `wlan_hdd_update_dbs_scan_and_fw_mode_config` (`0x242fe0`) -> `policy_mgr_get_updated_scan_and_fw_mode_config` (`0x177f3c`), and `policy_mgr_init_sbs_fw_config` (`0x166444`) sets bit 26 of `fw_mode_config_bits` when `enable_sbs=1`. `nxpeach` **never sends `0x401f`**.
2. **`WMI_FEATURE_SET_CMDID` (`0x404d`)** — `feature_set_cmd_send_tlv` (`0x14795c`):
   - **TLV**: `0x456`, len `24` (`0x18`).
   - Sent by `wma_rx_ready_event` (`0x3b1a3c`) immediately upon `WMI_READY_EVENTID`, carrying `policy_mgr_get_sbs_cfg` (`enable_sbs=1` from INI) and 5G/6G/EHT/MLO/scan feature flags. `nxpeach` **never sends `0x404d`**.
3. **`WMI_INIT_CMDID` (`0x1`) `HostServiceFlags` & `Flags2`** — `init_cmd_send_tlv` (`0x13c774..0x13c918`):
   - `HostServiceFlags` (`[x28, #308]`): Android unconditionally sets bits `1` (`0x2`) and `5` (`0x20`), plus `6` (`0x40`), `12` (`0x1000`), `17` (`0x20000`) when enabled. `nxpeach` only sets bit `4` (`0x10` for `RegCcExt`).
   - `Flags2` (`[x28, #304]`): Android sets bits `4..5`, `6` (`0x40`), `7` (`0x80`), `14` (`0x4000`), `16` (`0x10000`), `17`, `18`.
4. **`WMI_PDEV_SET_HW_MODE_CMDID` (`0x401e`)** — `send_pdev_set_hw_mode_cmd_tlv` (`0x1324dc`):
   - `nxpeach` (`peach_scan.c:1158`) sends `hw_mode_index = 1` (`DBS`), whereas Peach v2 advertises `SINGLE (0)` + `DBS_OR_SBS (5)` (and `4` SBS).
5. **Per-PDEV Chainmasks & `WMI_PDEV_PARAM_*`** — `hdd_configure_chain_mask` (`0x24b134`) -> `wlan_mlme_configure_chain_mask` (`0x1b26a4`):
   - With `gSetTxChainmask1x1=1`, `gSetRxChainmask1x1=1`, `gEnable2x2=1`, Android sends `0x48` (`72`), `0x49` (`73`), `1` (`TX_CHAIN_MASK`), `2` (`RX_CHAIN_MASK`).
6. **CTL / Regdomain (`0x4001`) + PDEV param `0x4c` (`76`)** — `wma_send_regdomain_info_to_fw` (`0x3a6de4`):
   - Sends `0x4001` (`send_regdomain_info_to_fw_cmd_tlv` @ `0x138d58`) followed by `WMI_PDEV_SET_PARAM_CMDID` `0x4c` (`76`).
7. **Coex Config (`0x29003`)** — `hdd_send_coex_config_params` (`0x24b184`) -> `ucfg_coex_send_multi_config` (`0x41c320`) -> `send_coex_config_cmd_tlv` (`0x13d484`).
