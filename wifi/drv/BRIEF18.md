# Round 18: cold-boot calibration WORKS on Windows; implement the in-driver chip restart that must follow it.

Same rules as `BRIEF17.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing, never write real
SSIDs/BSSIDs into files, keep `owner` lines and `*.r*` backups. Finish by creating `wifi\drv\done18` last.

## Owner changes since your 0.17.0.0 (current source = base, backup `peach_wlfw.c.r17`)
- 0.17.0.1 `peach_wlfw.c`: `QmiColdBootCal` (0 off; 1 CAL->wait->OFF->mission; 2 CAL->wait->mission; 3 CAL only),
  function `ColdBootCal()` called after `ConfigureAntenna()`, counters `QmiCal*`, `CalDoneCount` from WLFW 0x3e.

## Verified on the phone, 2026-12-03 01:57-02:14
- 0.17.0.0 matrix (all scan-complete except antsw): base 9 frames, `QmiBoardIdOverride=6` 14, `QmiHostCapAux=1` 8,
  `WmiCoexBtcMode` 0/1/2 10/13/11, `QmiBoardAssetOverride=6` (bdwlan.e06) 13. **5 GHz = 0 in every run.**
  `QmiAntennaSwitch=1`: firmware result 1 error 0x5e (NOT_SUPPORTED) -> WLFW stops. Firmware board id is 0xff
  (Android: `nubia_board_id 6 select : bdwlan.eff`, so Android loads the same file).
- **0.17.0.1 `QmiColdBootCal=2`: WLAN_MODE 7 accepted (result 0), WLFW_CAL_DONE_IND (0x3e) after 8377 ms** (Android
  logs `Calibration took 8392 ms`), then WLAN_MODE 0 (mission) is rejected (protocol error), MHI ends 0xff05.
- `QmiColdBootCal=1`: CAL ok, done after 8374 ms, WLAN_MODE 4 (OFF) ok, then `WLAN_INI` gets no answer (0xC000010D).
- Our firmware log (no cal) says `pkdet_enable :: cal data failed sanity so disabled`, `PDL_CAL_FUNC phyPkDetCal
  RC=0x1`: the RX path runs without calibration data. Strong candidate for the deaf receiver.

## What Android (cnss2.ko, strings confirmed) does
`cnss_fw_ready_hdlr` in `CNSS_IN_COLD_BOOT_CAL`: WLAN_MODE CALIBRATION -> `cnss_wlfw_cal_done_ind_cb` ->
`cnss_cold_boot_cal_done_hdlr`: WLAN_MODE OFF, free QDSS mem, `cnss_bus_dev_shutdown` (MHI power down + PCIe/SoC
power off), short delay, then `cnss_bus_dev_powerup` = full boot again (BHI/MHI/QMI) with HOST_CAP `cal_done`(0x1a)=1.
`CAL DB file not required as per BDF` (`Host BDF config: HW_XPA: 1 CalDB: 0`): the calibration result stays in the
host memory segments the firmware requested (cnss2 keeps `fw_mem` across the power cycle and hands the SAME
physical segments back on the second REQUEST_MEM when type/size match).

## Tasks
1. Implement `QmiColdBootCal=4`: CAL -> CAL_DONE -> WLAN_MODE OFF -> **in-driver chip restart** -> second full boot
   -> HOST_CAP 0x1a=1 -> RESPOND_MEM with the **identical** segments (same physical addresses, contents untouched) ->
   BDF/REGDB/M3/AUX as usual -> mission -> WMI -> scan.
   Restart options, in order of preference (switch-selectable, e.g. `QmiRestartMethod`):
   a. ath12k `ath12k_pci_power_down`/`power_up` path (`build/linux-ref/pci.c`: `ath12k_pci_sw_reset`,
      `ath12k_pci_soc_global_reset` PCIE_SOC_GLOBAL_RESET, `ath12k_mhi_stop`/`start`, clear/restore MHI/BHI state,
      wait for EE=PBL), then BHI (SBL) + BHIe (AMSS) again from the already-loaded firmware image.
   b. MHI `SOC_RESET_REQ` (MHI register 0xb0 = 1) + wait for PBL.
   The current BHI worker refuses anything but a fresh PCIe boot (`bhi-requires-fresh-pcie-boot`): add a guarded
   "warm restart" path that knows it reset the chip itself. PCIe link, BAR, MSI/IMSI, SMMU mappings stay as they are.
   No WLAN_EN/GPIO/PMIC changes (we cannot touch them from Windows).
2. Keep every DMA buffer the firmware may hold (WLFW mem segments, M3, AUX, TME, MHI rings must be re-initialised
   cleanly) and log: restart method, PBL wait time, second BHI/MHI/WLFW phases, second REQUEST_MEM list vs first
   (count/types/sizes, reused yes/no), HOST_CAP cal_done value, `QmiCalReused`.
3. Firmware crash safety: if anything fails after the restart, stop cleanly (no bugcheck), status in the registry.
4. Same bar: version 0.18.0.0, build + package, TEST.md (rows: `QmiColdBootCal=4` with each restart method), PLAN.md,
   then `done18`.
