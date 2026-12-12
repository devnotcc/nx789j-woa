# W5-5 Step 1: Board ID (`0xff`) and BDF / RegDB Investigation

**Verdict: RULED OUT.** Windows (`0xff` -> `bdwlan.eff`, `file_id = 0xff`) matches Android's exact BDF selection and QMI `file_id` on NX789J (`nubia_get_hw_id() == 6`). `bdwlan.eff` is not 2.4-only; it is the stock Android BDF for this phone.

---

## 1. How Android `cnss2.ko` Determines Board ID and Selects the BDF

1. **QMI `WLFW_CAP_RESP_V01` (`cnss_wlfw_tgt_cap_send_sync`)**:
   - `ui\wifi5g\ref\cnss2.ko`, `cnss_wlfw_tgt_cap_send_sync` (`0x24c28`):
     - At `0x24e44`: `ldrb w8, [x20, #0x10]` checks `resp->board_info_valid`.
     - When `board_info_valid == 0` (`cbz w8, 0x24f44`), it jumps to `0x24f44`: `mov w8, #0xff` / `str w8, [x21, #0x5f8]`, setting `plat_priv->board_info.board_id = 0xff`.
   - Thus, on WCN7880/NX789J, the firmware itself does not send a `board_info` TLV in `WLFW_CAP_RESP`, so **Android also gets `board_id = 0xff`**.

2. **BDF Filename Selection (`cnss_wlfw_bdf_dnld_send_sync`)**:
   - `ui\wifi5g\ref\cnss2.ko`, `cnss_wlfw_bdf_dnld_send_sync` (`0x255d0`):
     - For `BDF_ELF` (`type == 1`, jump-table case `0x25760`):
       - `0x25760`: `ldr w3, [x19, #0x5f8]` loads `plat_priv->board_info.board_id`.
       - `0x25764`: `cmp w3, #0xff`.
       - When `board_id == 0xff` (and bit 4 of `[x19, #0x5f0]` is clear at `0x2576c..0x25770`), `0x25774` calls `bl nubia_get_hw_id`.
       - `0x2577c`: `cmp w0, #0x6`. If `nubia_get_hw_id() == 6`, it branches to `0x25784` (`mov w8, #0x6665` / `movk w8, #0x66, lsl #16` -> `"eff"`, selecting **`bdwlan.eff`**). Otherwise (`0x258cc`), it selects `"elf"` (`bdwlan.elf`).
     - At `0x25b60..0x25b68`, `wlfw_bdf_download_req_msg_v01` sets `req->file_id = [x19, #0x5f8]` (`0xff`).

3. **Device Tree (`dt\live.dts`, `dt\dtbo_*.dts`, `dt\vb_*.dts`)**:
   - `dt\live.dts:10` has `qcom,board-id = <0x30008 0x00>;` (root SoC/platform board-id) and `dt\live.dts:40081` has `compatible = "qcom,msm-imem-board-id";`.
   - `dt\dtbo_00.dts:7` has `qcom,board-id = <0x0f 0x00>;`, `dt\dtbo_01.dts:7` has `qcom,board-id = <0x10021 0x00>;`, `dt\vb_00.dts:10` has `qcom,board-id = <0x00 0x00>;`.
   - None of the WLAN/CNSS nodes (`qcom,cnss-peach@b0000000` in `dt\dtbo_01.dts:4829` or `dt\live.dts`) carry a WLAN BDF `board-id` override property. Android's override is purely in `cnss2.ko` via `nubia_get_hw_id() == 6`.

---

## 2. Windows (`nxpeach`) vs Android Comparison

| Item | Android (`cnss2.ko`) | Windows (`peach_wlfw.c`) | Match? |
|---|---|---|---|
| `WLFW_CAP_RESP` TLV `0x11` | Absent -> `board_id = 0xff` (`0x24f44..0x24f4c`) | Absent -> `w->Board = 0xff` (`ui\wifi\nxpeach\peach_wlfw.c:822-826`) | **Yes** |
| BDF file loaded | `bdwlan.eff` when `nubia_get_hw_id() == 6` (`0x25774..0x25784`) | `bdwlan.eff` when `w->BoardAsset == 0xff` (`peach_wlfw.c:1225-1239`) | **Yes** |
| QMI `BDF_DOWNLOAD_REQ` `file_id` | `0xff` (`0x25b60..0x25b68`) | `0xff` (`w->Board`) | **Yes** |
| FW `ResetPhyInputCommon` log | `BDF/Board_ID = 0x0` (internal BDF header field) | `BDF/Board_ID = 0x0` (`live\wifi_mode8\diag16c.dec:15`, `diag_m8cal.dec:420`) | **Yes** |
| Prior overrides tested | — | `QmiBoardIdOverride=6` (`file_id=6` + `bdwlan.eff`): 0 5G frames (`wifi\drv\TEST.md:535`); `QmiBoardAssetOverride=6` (`bdwlan.e06`): 0 5G frames (`wifi\drv\TEST.md:539`) | Tested |

---

## 3. BDF and RegDB File Inspection (Read-Only)

1. **`bdwlan.eff` vs `bdwlan.elf` vs `bdwlan.e01..e40` (`wifi\fw\peach\`)**:
   - `bdwlan.eff`: 125,396 bytes, SHA256 `289a21aeb9a8fa07...`, ELF32 with `PH[0]` at offset `0x400`, `filesz = 123,600` bytes.
   - `bdwlan.elf`: 125,396 bytes, SHA256 `bcbff9dc75e36bbf...`, ELF32 with `PH[0]` at offset `0x400`, `filesz = 123,600` bytes.
   - **Diff `bdwlan.eff` vs `bdwlan.elf`**: only **6 bytes** differ in the entire 123,600-byte payload:
     - `0x0000a..0x0000b`: checksum (`0x965d` in `.eff` vs `0x91b1` in `.elf`)
     - `0x0a355..0x0a358`: `00 00 00 00` in `.eff` vs `24 13 c8 14` in `.elf`
   - All `bdwlan.e01..bdwlan.e40` are 125,288 bytes and differ from `bdwlan.eff` by 9,731–10,581 bytes.
   - **5 GHz capability in `bdwlan.eff`**: `bdwlan.eff` is the exact production BDF used by Android when 5 GHz works (`RESULTS.md:71`). On Windows with `bdwlan.eff`, firmware `ResetPhyInputCommon` (`live\wifi_mode8\diag_m8bten.dec:571-763`) tunes `phyId 1` across 5 GHz channels with `txCM 0x3 rxCM 0x3` (2x2 chains), and `ScanXlnaStats` (`RESULTS.md:108-109`) shows `wal_pm_set_xlna` and `wlan_arbiter_xlna_bypass` executing identically on `pdev 1` as on Android.

2. **`regdb.bin` (`wifi\fw\peach\regdb.bin`)**:
   - 24,278 bytes, identical to `refs\Project-WyUEFI\vendor\np05j-firmware\np05j-ath12k\regdb.bin`.
   - Windows already scans all 39 channels (11 in 2.4 GHz + 28 in 5 GHz) under `ScanAlpha2 "US"` (`RESULTS.md:95-97`).

---

## 4. Conclusion

Board ID `0xff` and BDF/`regdb.bin` selection are **not** the cause of 5 GHz RX deafness: Windows loads the exact same `bdwlan.eff`, `regdb.bin`, and `file_id = 0xff` as Android, and overriding `file_id` or the BDF asset to `0x06` was already tested and produced 0 5 GHz frames.
