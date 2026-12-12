# Round PS-1 Analysis: STA Power Save & MHI/PCIe Low Power

All WMI command IDs, parameter IDs, TLV tags/lengths, and MHI/PCIe suspend sequences below are verified by disassembling `ui\wifi5g\ref\qca_cld3_peach_v2.ko` and `ui\wifi5g\ref\cnss2.ko` (`aarch64-linux-gnu-objdump -d -r`) and reading `ui\wifi5g\ref\peach_v2\etc_WCNSS_qcom_cfg.ini`.

---

## 1. WMI STA Power Save Commands (`qca_cld3_peach_v2.ko`)

### 1.1 `WMI_STA_POWERSAVE_MODE_CMDID` (`0x9001`)
- **Call chain**:
  - `wma_enable_sta_ps_mode` (`.text+0x3bd81c`) / `wma_disable_sta_ps_mode` (`.text+0x3be21c`, calls `wmi_unified_set_sta_ps_mode` at `+0x3be290` with `val=0`)
  - `wmi_unified_set_sta_ps` (`.text+0x3be3a8`) -> `wmi_unified_set_sta_ps_mode` (`.text+0x12116c`) -> `send_set_sta_ps_mode_cmd_tlv` (`.text+0x135900`)
- **Command ID**: `0x9001` (`send_set_sta_ps_mode_cmd_tlv+0xb4`: `mov w3, #0x9001`)
- **Total WMI payload**: `12` bytes (`+0x54`: `mov w1, #0xc`, `+0xb0`: `mov w2, #0xc`)
- **TLV layout**:
  - `+0`: `TlvHeader = (0x6c << 16) | 8 = 0x006c0008` (`+0x6c`: `mov w9, #0x8`, `+0x74`: `movk w9, #0x6c, lsl #16`) — `WMITLV_TAG_STRUC_wmi_sta_powersave_mode_cmd_fixed_param`
  - `+4`: `vdev_id` (`u32`, `+0x80`: `stp w9, w19, [x8]`)
  - `+8`: `sta_ps_mode` (`u32`, `+0x84`: `cset w9, ne` from `val & 0xff`; `0` = `WMI_STA_PS_MODE_DISABLE`, `1` = `WMI_STA_PS_MODE_ENABLE`)

### 1.2 `WMI_STA_POWERSAVE_PARAM_CMDID` (`0x9002`)
- **Call chain**:
  - `wma_unified_set_sta_ps_param` (`.text+0x3bd07c`) / `target_if_pmo_send_vdev_ps_param_req` (`.text+0x46b90c`) / `target_if_vdev_mgr_sta_ps_param_send` (`.text+0x9bfa0`)
  - `wmi_unified_sta_ps_cmd_send` (`.text+0x120b7c`) -> `send_set_sta_ps_param_cmd_tlv` (`.text+0x132b40`)
- **Command ID**: `0x9002` (`send_set_sta_ps_param_cmd_tlv+0x88`: `mov w3, #0x9002`)
- **Total WMI payload**: `16` bytes (`+0x20`: `mov w1, #0x10`, `+0x84`: `mov w2, #0x10`)
- **TLV layout**:
  - `+0`: `TlvHeader = (0x6d << 16) | 12 = 0x006d000c` (`+0x38`: `mov w9, #0xc`, `+0x40`: `movk w9, #0x6d, lsl #16`) — `WMITLV_TAG_STRUC_wmi_sta_powersave_param_cmd_fixed_param`
  - `+4`: `vdev_id` (`u32`, `+0x58..0x5c`)
  - `+8`: `param_id` (`u32`, `+0x60..0x64`)
  - `+12`: `value` (`u32`, `+0x68..0x6c`)

#### Observed `WMI_STA_PS_PARAM_*` IDs and Values:
| `param_id` | Name (qcacld-3.0) | Citation in `qca_cld3_peach_v2.ko` | Meaning / Observed Values |
|---:|---|---|---|
| `0` | `WMI_STA_PS_PARAM_RX_WAKE_POLICY` | `wma_set_force_sleep` (`0x3bdf48`), `.rodata.str1.1+0x16d247` (`"Setting wake policy to %d vdevId %d"`) | `1` on PS enable (`WMI_STA_PS_RX_WAKE_POLICY_POLL_UAPSD`), `0` on disable (`WMI_STA_PS_RX_WAKE_POLICY_OPEN`) |
| `1` | `WMI_STA_PS_PARAM_TX_WAKE_THRESHOLD` | `wma_set_force_sleep` (`0x3bdf88`), `.rodata.str1.1+0x1198c4` (`"Setting TxWake Threshold vdevId %d"`) | `0` when `max_ps_poll != 0` (`WMI_STA_PS_TX_WAKE_THRESHOLD_NEVER`), `1` when `max_ps_poll == 0` or PS disable (`ALWAYS`) |
| `3` | `WMI_STA_PS_PARAM_INACTIVITY_TIME` | `wma_set_force_sleep` (`0x3bde18`), `.rodata.str1.1+0x7fe75` (`"Set Tx/Rx InActivity vdevId %d InAct %d"`); also `target_if_pmo_send_vdev_ps_param_req` table `.rodata+0x6b768[0]` | Data inactivity time in ms (`u16` at `[x24+4]`; `sme_ps_set_powersave+0xf8` at `0x370440` forces `1500` ms `0x5dc` when `enable=1` and `ito_override=0`) |
| `4` | `WMI_STA_PS_PARAM_UAPSD` | `wma_enable_sta_ps_mode` (`0x3bda98`, `0x3bd954`), `wma_disable_sta_ps_mode` (`0x3be338`), `.rodata.str1.1+0x96f15` (`"Enable Uapsd vdevId %d Mask %d"`) | U-APSD AC bitmask (`0` = disabled / legacy PS-Poll) |
| `6` | `WMI_STA_PS_PARAM_QPOWER_PSPOLL_COUNT` | `wma_set_force_sleep` (`0x3bdd6c`), `.rodata.str1.1+0x2b3bd` (`"Set Force Sleep vdevId %d val %d"`); also `.rodata+0x6b768[3]` | Max PS-Poll count / QPower force-sleep param |
| `10` (`0xa`) | `WMI_STA_PS_PARAM_ITO_COUNT` | `wma_enable_sta_ps_mode` (`0x3bdbcc`), `.rodata.str1.1+0xd27e6` (`"Set ITO count to %d for vdevId %d"`); also `.rodata+0x6b768[5]` | Inactivity timeout retry count (from `wma+0x103f`) |
| `12` (`0xc`) | `WMI_STA_PS_PARAM_QPOWER_MAX_TX_BEFORE_WAKE` / Spec Wake | `wma_set_force_sleep` (`0x3bdeac`), `.rodata.str1.1+0x43c4c` (`"Set Spec wake vdevId %d InAct %d"`); also `.rodata+0x6b768[6]` | Speculative wake interval (`u16` at `[x24+6]`) |

*(Note: `wma_enable_sta_ps_mode` also sends `WMI_STA_POWERSAVE_MODE_CMDID` = `0x9001` via `wmi_unified_set_sta_ps_mode` when enabling/disabling STA PS.)*

---

## 2. VDEV & PDEV Power Parameters (`qca_cld3_peach_v2.ko`)

### 2.1 `WMI_VDEV_SET_PARAM_CMDID` (`0x5008`)
- **Function**: `send_vdev_set_param_cmd_tlv` (`.text+0x132e54`)
- **Command ID**: `0x5008` (`+0xa8`: `mov w3, #0x5008`), total length `16` bytes (`+0x2c`: `mov w1, #0x10`).
- **TLV layout**:
  - `+0`: `TlvHeader = (0x5f << 16) | 12 = 0x005f000c` (`+0x44`: `mov w8, #0xc`, `+0x4c`: `movk w8, #0x5f, lsl #16`) — `WMITLV_TAG_STRUC_wmi_vdev_set_param_cmd_fixed_param`
  - `+4`: `vdev_id` (`u32`)
  - `+8`: `param_id` (`u32`)
  - `+12`: `param_value` (`u32`)
- **Power-related `WMI_VDEV_PARAM_*` IDs** (from `target_if_pmo_send_vdev_update_param_req` `.text+0x46b768`, lookup table `.rodata.cst16+0x1a0`, and `target_if_vdev_mlme_id_2_wmi` `.text+0x9c794`):
  - `0x04` (`4`): `WMI_VDEV_PARAM_LISTEN_INTERVAL` (`pmo_core_config_listen_interval` `+0x45f9dc`, `hdd_config_listen_interval` `+0x20c1a0` caps `< 11`)
  - `0x47` (`71`): `WMI_VDEV_PARAM_DTIM_POLICY` (`pmo_core_config_listen_interval` `+0x45fa08`: `2` = `NORMAL_DTIM` / `.rodata.str1.1+0xd3b3d`)
  - `0xa8` (`168`): `WMI_VDEV_PARAM_MODULATED_DTIM` (`pmo_core_config_modulated_dtim` `.text+0x45ffd8` / `pmo_core_config_forced_dtim` `.text+0x45fe6c`)
  - `0x7a` (`122`): `WMI_VDEV_PARAM_MAX_MODULATED_DTIM` / telescopic DTIM (`pmo_vdev_update_param_req` index 3)

### 2.2 `WMI_PDEV_SET_PARAM_CMDID` (`0x4003`)
- **Function**: `send_pdev_param_cmd_tlv` (`.text+0x132280`)
- **Command ID**: `0x4003` (`+0xec`: `mov w3, #0x4003`), total length `16` bytes (`+0x30`: `mov w1, #0x10`).
- **TLV layout**:
  - `+0`: `TlvHeader = (0x52 << 16) | 12 = 0x0052000c` (`+0x48`: `mov w8, #0xc`, `+0x50`: `movk w8, #0x52, lsl #16`) — `WMITLV_TAG_STRUC_wmi_pdev_set_param_cmd_fixed_param`
  - `+4`: `pdev_id` (`u32`)
  - `+8`: `param_id` (`u32`)
  - `+12`: `param_value` (`u32`)
- **Power-related `WMI_PDEV_PARAM_*`**:
  - `0x2c` (`44`): `WMI_PDEV_PARAM_IDLE_PS_CONFIG` (IMPS — `wma_enable_disable_imps` `.text+0x3bfc7c`, `+0x44`: `mov w8, #0x2c`).

---

## 3. `etc_WCNSS_qcom_cfg.ini` Values & Android Timing

From `ui\wifi5g\ref\peach_v2\etc_WCNSS_qcom_cfg.ini`:
- `gEnableModulatedDTIM=3` (line 245) — modulated DTIM factor 3
- `gMaxLIModulatedDTIM=6` (line 246) — max listen interval modulated DTIM 6
- `enable_mod_dtim_on_system_suspend=1` (line 247) — apply modulated DTIM on system suspend
- `gEnableTelescopicDTIM=9` (line 116) — telescopic DTIM max 9
- `enable_teles_dtim_only_on_system_suspend=1` (line 117) — telescopic DTIM only on system suspend
- `gRuntimePM=2` (line 103), `gRuntimePMDelay=500` (line 104) — runtime PM enabled with 500 ms idle delay
- `gHwFilterMode=3` (line 166) — drop broadcast/multicast in DTIM except ARP & ICMPv6
- `gEnableIcmpOffload=1` (line 168), `gMCAddrListEnable=1` (line 201)
- `gEnableBmps`, `gEnableImps`, `gDataInactivityTimeout`: **not overridden** in `etc_WCNSS_qcom_cfg.ini`, so `qca_cld3_peach_v2.ko` uses built-in defaults (BMPS enabled, IMPS enabled, default data inactivity `1500` ms as seen in `sme_ps_set_powersave+0xf8` `mov w22, #0x5dc`).

**When Android sends them**:
1. **After STA connect (normal active/screen-on)**:
   - `sme_ps_set_powersave` -> `wma_enable_sta_ps_mode` enables STA power save (`WMI_STA_POWERSAVE_MODE_CMDID` = `1`) and configures `RX_WAKE_POLICY=1`, `TX_WAKE_THRESHOLD=0` (or `1`), `INACTIVITY_TIME` (`1500` ms default), `UAPSD=0`, `QPOWER` / `SPEC_WAKE` params. Firmware enters BMPS/sleep between beacons when data is idle and wakes on TX or TIM/PS-Poll.
2. **On screen-off / system suspend**:
   - `pmo_core_config_modulated_dtim` / `pmo_core_config_listen_interval` updates `WMI_VDEV_PARAM_MODULATED_DTIM` (`0xa8`) / `WMI_VDEV_PARAM_LISTEN_INTERVAL` (`0x04`) (because `enable_mod_dtim_on_system_suspend=1` and `enable_teles_dtim_only_on_system_suspend=1`), enables WoW/offload filters (`gHwFilterMode=3`), and triggers `cnss_pci_suspend` (MHI M3 + PCIe D3hot + link down).

---

## 4. MHI / PCIe Low Power on Idle (`cnss2.ko`)

Disassembly of `ui\wifi5g\ref\cnss2.ko`:
1. `cnss_pci_suspend_bus` (`.text+0x1389c`):
   - `+0x20`: calls `cnss_pci_set_mhi_state(pci_priv, 6)` (`CNSS_MHI_SUSPEND` -> `mhi_pm_suspend`, transitions MHI to **M3**).
   - `+0x3c..+0x90`: `pci_clear_master`, `pci_save_state` + `pci_store_saved_state`, `pci_disable_device`, `pci_set_power_state(pdev, 3)` (**PCI_D3hot**).
   - `+0xfc`: `cnss_set_pci_link(pci_priv, 0)` (tears down PCIe link via `msm_pcie_pm_control`).
2. `cnss_auto_suspend` (`.text+0x14250`):
   - Calls `cnss_pci_suspend_bus` (`+0x84`) and `cnss_setup_bus_bandwidth(plat_priv, 0, 0)` (`+0x58`).
3. `cnss_pci_runtime_suspend` (`.text+0x1e618`) & `cnss_pci_suspend` (`.text+0x1e130`):
   - Both invoke the WLAN driver suspend/runtime-suspend callback and then `cnss_pci_suspend_bus` (MHI M3 + D3hot + link off).
4. **MHI M2** (autonomous link idle):
   - `cnss2.ko` imports `mhi_set_m2_timeout_ms`, `mhi_device_get_sync`, `mhi_device_put` from `mhi_host.ko`. MHI M0 <-> M1 <-> M2 requires `mhi_host` to handle M1->M2 transitions and **every** PCIe BAR MMIO access to assert `WakeDb` (wake device to M0) and release it when idle.

### Classification: "Safe Now" vs "Needs D-state / Transport Work"

| Mechanism | Classification | Rationale |
|---|---|---|
| **802.11 STA Power Save** (`WMI_STA_POWERSAVE_MODE_CMDID` `0x9001`, `WMI_STA_POWERSAVE_PARAM_CMDID` `0x9002`, `WMI_VDEV_PARAM_LISTEN_INTERVAL` `0x4`, `WMI_VDEV_PARAM_DTIM_POLICY` `0x47`, `WMI_VDEV_PARAM_MODULATED_DTIM` `0xa8`) | **SAFE NOW** | Pure WMI control commands sent over CE2 while chip is in D0/M0. Firmware handles RF/BB sleep between beacons/DTIMs and wakes on TX or TIM/PS-Poll. Zero D-state or PCIe link changes required. |
| **MHI M2 (autonomous link idle)** | **NEEDS D-STATE / TRANSPORT WORK** | In `nxpeach`, `peach_ce.c` and `peach_dp.c` read/write BAR MMIO (`WindowSelect`, CE/DP ring tails) directly without `WakeDb` refcounting (`mhi_device_get_sync`/`put`), and `peach_mhi.c` has no M1->M2 event handler. Entering M2 without wrapping every MMIO access risks bus hangs/NOC errors. |
| **MHI M3 + PCIe D3hot + Link Down** (`cnss_pci_suspend_bus`) | **NEEDS D-STATE WORK** | `nxpeach.c` stays in D0 (`ReportInactiveOnPowerDown = WdfFalse`, no `D0Exit` MHI suspend, no PCIe config save/restore, no WoW WMI handshake, no wake GPIO/PME). |
