# Round W5-2 Analysis (`done-4`)

## 1. Why `W5InitFlags = 1` Killed `WMI_READY` (and Bisection Prediction)

In `0.22.0.0`, `W5InitFlags = 1` combined three changes in `SendWmiInit` (`peach_ce.c`):
1. **`cfg->NumVdevs = 5`** (while `AllocateWmiHostMem(c, 4, 16)` in `peach_ce.c:1029-1046` still allocated per-vdev host memory chunks for **`4`** vdevs!).
   - In `AllocateWmiHostMem`, `if (req->NumUnitInfo & 1) units = NumVdevs;` sizes firmware's per-vdev host memory pools. Passing `cfg->NumVdevs = 5` with only 4 vdevs' worth of host memory chunks is a direct resource-vs-memory mismatch.
2. **`cfg->HostServiceFlags |= (1UL << 1) | (1UL << 5)`** (`0x32` total with `RegCcExt` bit 4):
   - In `qca_cld3_peach_v2.ko` `init_cmd_send_tlv` (`0x13c774`, `0x13c824`), bits 1 (`0x2`) and 5 (`0x20`) are set **unconditionally** (`orr #0x2`, `orr #0x20`).
   - Note: `HostServiceFlags` advertises host-side support/offload capabilities (e.g., `REG_CC_EXT` bit 4, ring/offload features).
3. **`cfg->Flags2 |= (1UL << 6) | (1UL << 7)`** (`0x2E0` total):
   - In `init_cmd_send_tlv` (`0x13c798..0x13c7bc`), bits 6 (`0x40`) and 7 (`0x80`) are **conditional** on `[x23, #324]` and `[x23, #328]` being non-zero! They are NOT unconditional flags.

### Prediction (which part killed `WMI_READY`)
- **Primary suspect**: `NumVdevs = 5` without matching `AllocateWmiHostMem(c, 5, 16)` (and/or `Flags2` bits 6/7 claiming an unconfigured target capability).
- **Least likely to hang**: `W5InitHostSvc` (bits 1 & 5 are unconditional in `qca_cld3_peach_v2.ko`).
- **Bisection plan in Step 5**: Split into `W5InitVdevs` (updating BOTH `AllocateWmiHostMem` and `cfg->NumVdevs` to `5`), `W5InitHostSvc` (bits 1 & 5 only), and `W5InitFlags2` (bits 6 & 7 only), all default `0`.

---

## 2. `WMI_INIT_CMDID` `hw_mode_config` + `wmi_pdev_band_to_mac` (`0x24b`)

From `init_deinit_prepare_send_init_cmd` (`0x9376c..0x93854`), `init_deinit_derive_band_to_mac_param` (`0x934bc..0x9376c`), and `init_cmd_send_tlv` (`0x13cba4..0x13ccf4`) in `ref/qca_cld3_peach_v2.ko`:

- Because `WMI_SERVICE_EXT_MSG` (bit `92`) is enabled on Peach v2 (`init_deinit_is_service_ext_msg` @ `0x97878` returns `0`), Android **always** calls `init_deinit_derive_band_to_mac_param` (`0x934bc`) and appends two TLVs **immediately after `host_mem_chunks`** in `WMI_INIT_CMDID` (`0x1`):
  1. **`wmi_pdev_set_hw_mode_cmd_fixed_param`** / `hw_mode_config` (`0x13cbb8..0x13cbd8`):
     - TLV header: `0x0203000c` (`tag = 0x203`, `len = 12` bytes -> 16 bytes total)
     - `[+4]` = `pdev_id` (`0`)
     - `[+8]` = `hw_mode_index` (`5` = `DBS_OR_SBS`, or `preferred_hw_mode`)
     - `[+12]` = `num_band_to_mac` (e.g. `2` for dual-MAC: MAC 0 + MAC 1)
  2. **`WMITLV_TAG_ARRAY_STRUC` (`0x12`) of `wmi_pdev_band_to_mac`** (`0x13cbbc..0x13ccf0`):
     - Array header: `(0x0012 << 16) | (num_band_to_mac * 16)`
     - Each `16`-byte entry:
       - `[+0]` = `0x024b000c` (`WMITLV_TAG_STRUC_wmi_pdev_band_to_mac`, `tag = 0x24b`, `len = 12`)
       - `[+4]` = `pdev_id` (`0` for MAC 0, `1` for MAC 1)
       - `[+8]` = `start_freq` (MHz, e.g. `2412` for 2.4 GHz, `4900` or `Low5Ghz` for 5 GHz)
       - `[+12]` = `end_freq` (MHz, e.g. `2484` for 2.4 GHz, `5925` or `High5Ghz` for 5 GHz)

**Why this matters for `phyId=1 reloadIni=0 / WMAC1_DIS:1`**:
`nxpeach`'s `SendWmiInit` (`peach_ce.c:1073-1147`) sends **zero** `hw_mode_config` and **zero** `band_to_mac` TLVs! Firmware never gets the initial `band_to_mac` assignment telling it which `pdev_id` / MAC owns `5 GHz` (`4900..5925 MHz`) at `WMI_INIT` time.

---

## 3. Firmware Response Events for `HW_MODE` & `DUAL_MAC_CONFIG`

- **`WMI_PDEV_SET_HW_MODE_RESP_EVENTID` (`0x4010`, TLV `0x206`)**:
  - `peach_scan.c:746-752` currently ignores the event if `Le32(tlv) != Pdev` (`0`). We will log `W5HwModeRespSeen`, `W5HwModeRespPdev`, `W5HwModeRespStatus`, and `W5HwModeRespMode` unconditionally whenever `0x4010` arrives.
- **`WMI_PDEV_SET_DUAL_MAC_CONFIG_RESP_EVENTID` (`0x4012`, TLV `0x207`)**:
  - `wma_pdev_set_dual_mode_config_resp_evt_handler` (`0x3ae8e4..0x3ae98c`) reads `status` at offset `+8` of `fixed_param` (`pdev_id` at `+4`).
  - `peach_scan.c` will wait up to 500 ms after sending `0x401f` and log `W5DualMacRespSeen`, `W5DualMacRespStatus` (and `ScanEvents` also captures any `0x4011`..`0x4013` event IDs).
