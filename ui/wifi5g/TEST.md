# nxpeach 0.22.2.0 Test Guide (Round W5-3)

All `W5*` switches default to `0` (OFF).

## Registry Parameters Path

`HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters`

## Important Test Rules

- Always set `ImsiMode = 8` (not `Mode`) and `BhiArm = 1` for scan tests.
- **Reboot before each run**: changing `W5*` or `Qmi*` flags requires a full Windows reboot so the PCIe Wi-Fi chip cold-starts cleanly.
- Never paste real SSIDs, BSSIDs, MACs, passphrases, or PMKs into logs or reports.

---

## Run 1: `W5ChainMask5g = 1`

Tests `WMI_PDEV_SET_PARAM_CMDID` (`0x4003`, `Pdev = 0`) for per-band TX/RX 2G/5G chainmasks (`0x48..0x4b = 3` per `wlan_mlme_configure_chain_mask` `0x1b2884..0x1b292c`).

Set in `Parameters`:
```text
ImsiMode       = 8
BhiArm         = 1
W5ChainMask5g  = 1
W5Scan5gFrames = 1
W5Scan5gChanRx = 1
```

Reboot and run scan. Check `W5ChainMask5gSent`, `W5ChainMask5gStatus`, `W5Scan5gFrames`, `ScanFramesByBand`.

---

## Run 2: `W5SoftSku = 1` + `W5SoftSkuPath`

Tests `WLFW_SOFT_SKU_INFO_REQ` (`0x60`) after `tmel_peach_20.elf` using a file path configured in `W5SoftSkuPath` (`REG_SZ`). If `W5SoftSkuPath` is missing/empty/invalid or the file is absent, `W5SoftSku` does nothing.

Set in `Parameters`:
```text
ImsiMode       = 8
BhiArm         = 1
W5SoftSku      = 1
W5SoftSkuPath  = C:\peach-stage1\fw\<file>.pfm   (REG_SZ; or \??\C:\...)
W5Scan5gFrames = 1
W5Scan5gChanRx = 1
```

Reboot and run scan. Check `W5EffectiveSoftSku`, `W5SoftSkuLoadedPath`, `W5SoftSkuStatus`, `W5Scan5gFrames`, `ScanFramesByBand`.

---

## Run 3 (Optional): `W5BdfElf = 1` (`bdwlan.elf` vs `bdwlan.eff`)

Kept as a switch to select `C:\peach-stage1\fw\bdwlan.elf` instead of `bdwlan.eff`.

Set in `Parameters`:
```text
ImsiMode       = 8
BhiArm         = 1
W5BdfElf       = 1
W5Scan5gFrames = 1
W5Scan5gChanRx = 1
```

Reboot and run scan. Check `W5EffectiveBdfElf`, `QmiBoardPath`, `QmiBoardBytesAccepted`, `QmiBoardResult`.
