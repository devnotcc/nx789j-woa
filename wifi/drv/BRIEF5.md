# Round 5: BHI WORKS (MSI + DMA proven). Next: MHI bring-up to mission mode

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done5` (last step, also if blocked).

## Verified on the phone, 2026-12-01 (full log: `..\..\PLAN.md`, entries dated 2026-12-01)
1. Your round-4 mode 4 ran. First failure: `ZwFlushKey` on `BhiArm` returned `STATUS_REGISTRY_IO_FAILED` (0xC000014D)
   that early in boot; the owner made it non-fatal with a bounded retry (`peach_bhi.c`, values `BhiArmFlushStatus/Tries`).
2. Next run: **MSI delivered** (ISR count 1, `LastIsrStatus` 0x40000 = iMSI bank 5 bit 18 -> INTID 178). But right after
   TXDB every BAR read was 0xFFFFFFFF and the phone reset itself: the chip's DMA hit the apps SMMU unmapped.
3. SMMU facts (read from UEFI and from Windows; both fine under Gunyah): apps SMMU MMU-500 at 0x15000000, 4 KB pages,
   NUMSMRG 132, 83 CBs, `sCR0` 0x240406 (**USFCFG=1, unmatched streams fault**). Firmware leaves only 4 valid SMRs:
   SID 0x60 (UFS) -> CB0, 0x40 (USB) -> CB1, 0x800 mask 2 (MDSS) -> CB2, 0x480 -> CB3, all stage-1. The booted ACPI has
   **no IORT** (and no CSRT), so Windows never touches the SMMU and the DMA adapter returns physical addresses. UFS works
   with those, so CB0 is identity for HLOS RAM.
4. Fix (owner, `nxpeach.c` `PeachSmmu()`, driver 0.4.3.0): with `Parameters\SmmuShare=1` in mode 4 the driver adds
   SMR[first free] = valid | mask 1 | 0x1400 (covers PCIe0 SIDs 0x1400 and 0x1401) with the UFS S2CR (CB0). Logged:
   `SmmuResult 1`, `SmmuGfsr 0`.
5. **Result: `BhiPhase=bhi-success`**, `BHI_STATUS` 0x9F2C9919 (state 2 + our sequence 0x1F2C9919), MSI delivered,
   chip stays on the link, system stable. Image = first 0x80000 bytes of `amss20.bin`, buffer PA 0xFF73D000.
   `BhiExecEnv` was still 0 when the report was written (right after the status change).
6. Constraints that stay: exactly **one MSI** (INTID 178; MHI must run all event rings on vector 0, as ath11k/ath12k's
   "one MSI" mode does); BAR0 2 MB at 0x43E00000, BAR2 32 KB; DMA = physical addresses below 4 GB are known to work
   (keep using the KMDF DMA adapter / common buffers; the SMR trick must be re-applied every boot, keep `PeachSmmu`).
   Chip reset only via a fresh `pcie-once` boot. Device ID 17CB:110E rev 1, SoC version 0x40210200 ("Peach" v2.0).

## Tasks
0. **Quick check first (≤ 30 min):** search for a Qualcomm Windows WLAN driver whose INF lists `PCI\VEN_17CB&DEV_110E`
   (Microsoft Update Catalog, OEM driver packs for Snapdragon X / X2 laptops, `qcwlan*.inf`). The OnePlus Open project
   (`..\..\refs\oneplus-open-windows`, WCN7850) got Wi-Fi with the stock `qcwlanhmt8380.sys`. If a matching driver
   exists, report where to get it (do not download binaries into the repo), what it needs (MSI count, ACPI devices
   such as WCN0/_DSD, sleep clock, firmware file names) and stop the MHI work below.
1. Otherwise, extend nxpeach with an MHI mode (e.g. `ImsiMode=5`) that continues after BHI, following Linux
   `drivers/bus/mhi/host` (boot.c `mhi_fw_load_handler`, BHIe vector tables, `mhi_ready_state_transition`, M0) and
   ath12k/ath11k `mhi.c` (channel config, one-MSI mode, `MHI_ER_CTRL`/data event rings, timeouts). Steps, each with a
   bounded wait, a breadcrumb and register snapshots: wait for EE change after BHI (log EE/MHISTATUS over time), BHIe
   load of the remaining firmware (which file/segments, from `..\fw\peach\` names and stock Android logs in
   `..\..\live\wifi_android\`), MHI READY -> M0 with context arrays and command/event rings in common buffers,
   then open the IPCR channels (20/21) and log the first QRTR/QMI packets the chip sends (hex dump into the registry
   or a file). No WLAN data path yet.
2. Same engineering bar as before: build with `build.sh` + `Package.ps1`, bump the version, safe failure, cleanup on
   stop, update `TEST.md` with the exact runbook (registry values, firmware files and their sha256 to copy to
   `C:\peach-stage1\fw\`) and an interpretation table.
3. Create `wifi\drv\done5` with a short summary, last.
