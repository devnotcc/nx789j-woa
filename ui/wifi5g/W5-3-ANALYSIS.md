# Round W5-3 Analysis: QMI BDF/HDS/SoftSKU & Per-Band Chainmask

## 1. Firmware Log Proof (`live\wifi_mode8\m17\g6.dec` lines 402–520)

- PHY 1 (`phyId 1`, 5 GHz) tunes to `5885`, `5745`, `5765`, and `5785` MHz with `txCM 0x3 rxCM 0x3` (`ResetPhyInputCommon`).
- Probe requests are transmitted on 5 GHz (`txFrameUsec` increments `0 -> 83 -> 166 -> 249 -> 332`), yet `preRxFrameUsec` stays `0` and `rxFrameUsec` stays frozen at `864` (unlike PHY 0 2.4 GHz, where `rxFrameUsec` grows `1728 -> 8124` and `preRxFrameUsec` grows `1037 -> 8701`).
- Also observed on PHY 1: `phyrf_reset_IsChannelSwitchFCS: Scan FCS failed, phyId=1, doScanCalFcsFlag=1, doCalTPC=0, reloadIni=0` and `WHAL_COEX_CXC_TLV: ... WMAC1_DIS:1, WMAC2_DIS:0`.
- Conclusion: 5 GHz is deaf at the RF/BDF/PHY layer, not dropped in WMI or data-path.

---

## 2. QMI WLFW Differences (`cnss2.ko` vs `peach_wlfw.c`)

### A. Nubia Custom BDF Selection (`bdwlan.elf` vs `bdwlan.eff`)
- In `cnss2.ko` `cnss_wlfw_bdf_dnld_send_sync` (`0x25760..0x258ec`, `"cnss_adapt_bdf_name_for_hbs_by_nubia_hw_id"`):
  - When `board_id == 0xff` (`QmiTargetBoardId == 0xff`), `cnss2.ko` calls `nubia_get_hw_id()` (`0x25774`):
    - `nubia_get_hw_id() == 6`: loads `bdwlan.eff` (`0x25788`), AND in `qca_cld3_peach_v2.ko` (`ucfg_policy_mgr_psoc_open` @ `0x1894e0..0x189518`, `hdd_should_disable_hbs_by_nubia_hw_id`), HBS is disabled.
    - `nubia_get_hw_id() != 6`: loads `bdwlan.elf` (`0x258d0`).
- `peach_wlfw.c` (`1116`, `1225-1239`) hardcodes `bdwlan.eff` for `0xff` and cannot select `bdwlan.elf` via `QmiBoardAssetOverride`.

### B. Missing `hds.bin` (`bdf_type = 6`)
- In `cnss2.ko` `cnss_driver_event_work` (`0xbeac..0xbebc`) and `cnss_wlfw_bdf_dnld_send_sync` (`0x257c8`):
  - `cnss2.ko` downloads `hds.bin` via `WLFW_BDF_DOWNLOAD_REQ_V01` (`0x25`) with `bdf_type = 6` (TLV `0x15 = 6`) right before `regdb.bin` (`bdf_type = 4`) and `bdwlan` (`bdf_type = 1`).
  - `peach_wlfw.c` never sends `hds.bin`.

### C. Missing Soft-SKU License (`cnss_softsku_peach.pfm`, QMI `0x60`)
- In `cnss2.ko` `cnss_driver_event_work` (`0xbe9c..0xbea8`), `cnss_pci_load_sku_license` (`0x1508c`), and `cnss_wlfw_soft_sku_dnld_send_sync` (`0x25f30..0x2614c`):
  - `cnss2.ko` loads `cnss_softsku_peach.pfm` and sends QMI `WLFW_SOFT_SKU_INFO_REQ` (`0x60`) with DMA address (TLV `1`, 8 bytes) and size (TLV `2`, 4 bytes) right after `tmel_peach_20.elf` and before `hds.bin` / `regdb.bin` / `bdwlan`.
  - `peach_wlfw.c` never sends QMI `0x60`.

### D. Ruled-Out / Already-Present QMI Controls
- `WLFW_INI_REQ` (`0x2f`, `cnss_wlfw_ini_send_sync` @ `0x29c68`): only sets `fw_log_mode`, which `peach_wlfw.c:1079` already sends (`ByteTlv(w, 0x10, 1)`).
- `WLFW_HOST_CAP_REQ` (`0x34`, `cnss_wlfw_server_arrive` @ `0x2c734..0x2c7b0`): sends MLO TLVs `0x21..0x26` unconditionally on Peach (`0x1109`); `peach_wlfw.c:1161` already has `QmiHostCapMlo` (default `0`), plus `QmiHostCapAux` and `QmiAntennaSwitch`/`QmiAntennaGrant`.

---

## 3. Per-Band WMI Chainmask Params (`qca_cld3_peach_v2.ko`)

- In `qca_cld3_peach_v2.ko` `wlan_mlme_configure_chain_mask` (`0x1b2884..0x1b292c`), Android sends `WMI_PDEV_SET_PARAM_CMDID` (`0x4003`, TLV `0x52`, `Pdev = 0`) for per-band chainmask parameters:
  - `0x48` (`WMI_PDEV_PARAM_TX_CHAIN_MASK_2G`) = `3`
  - `0x49` (`WMI_PDEV_PARAM_RX_CHAIN_MASK_2G`) = `3`
  - `0x4a` (`WMI_PDEV_PARAM_TX_CHAIN_MASK_5G`) = `3`
  - `0x4b` (`WMI_PDEV_PARAM_RX_CHAIN_MASK_5G`) = `3`
- `peach_scan.c` currently never sends `0x48..0x4b`.

---

## 4. Ranked Round W5-3 Candidates (All Default `0` / OFF)

1. **`W5BdfElf = 1`** (`bdwlan.elf` vs `bdwlan.eff` — Nubia HBS/HW-ID BDF override)
2. **`W5HdsBin = 1`** (`hds.bin`, `bdf_type = 6` before `regdb.bin`)
3. **`W5SoftSku = 1`** (`cnss_softsku_peach.pfm`, QMI `0x60` after `tmel_peach_20.elf`)
4. **`W5ChainMask5g = 1`** (`WMI_PDEV_SET_PARAM` `0x48..0x4b = 3`)
5. *(Existing in `peach_wlfw.c`)*: `QmiHostCapMlo = 1`, `QmiHostCapAux = 1`
