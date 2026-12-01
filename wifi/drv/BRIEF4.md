# Round 4: nxpeach STARTS with a real MSI. Connect it, prove delivery, and do the first BHI boot step

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done4` (last step, also if blocked).

## What changed since round 3 (all verified on the phone, 2026-11-30 ~19:50)
Full log: `..\..\PLAN.md` (entry "nxpeach STARTS (problem 0) WITH AN MSI, NO ITS").
1. Round 3's approach (drop all MSI requirements) made pci.sys fail the start instantly with 0xC0000366; a line
   GSIV in the requirements gave code 12. Both are dead ends.
2. **Working design (the owner's agent built it):** the boot app, behind one-shot `\EFI\nx\peach-v2m-once`
   (`PeachV2m.h`, `stage_v2m.py`, `build_v2m.sh` -> `UsbHostPeachV2m.efi`), now
   - adds a MADT **GIC MSI Frame** (type 13): base = an ACPI-NVS page below 4 GB (logged per boot, e.g. 0xD0829000),
     flags 1, SPI base **178**, count 1. Windows' GICv3 HAL then has MSI support without any ITS
     (`HalpGic3V2MLines`). Windows programs MSI address = frame + 0x40, data = 178.
   - programs the DesignWare iMSI-RX to catch exactly that address: DBI 0x820 = frame + 0x40, 0x824 = 0, controller
     bank 5 (DBI 0x864 enable / 0x868 mask / 0x86C status W1C) bit 18 enabled. data 178 = bank 5 bit 18 -> output
     msi5 -> DT SPI 146 -> INTID 178 (mainline sm8750 msi0..7 = SPI 141..148; mapping not yet proven by an event).
   - patches PCI0 `_OSC` so the OS gets no native PCIe capability control. Reason (from pci.sys disassembly): with
     native control pci.sys runs `ExpressValidateFabricTopology`, which rejects a type-0 endpoint that has no Express
     port above it (our root port is hidden); the compatibility path has no such check.
   - The INF (0.3.1.0, `nxpeach.inf`) sets `MSISupported=1`, `MessageNumberLimit=1` and `Parameters\LineGsiv=1`
     (= keep PCI interrupt requirements; the filter returns unchanged).
3. **Result:** `PCI\VEN_17CB&DEV_110E...` problem 0, driver phase `memory-only`: `InterruptResources=1`
   (raw MessageCount 1, translated vector 0xA01, flags 7), BAR0 0x43E00000 (2 MB), BAR2 0x43DF8000 (32 KB),
   SoC version 0x40210200 via window 0x40000036. Endpoint Command 0x406 (MEM + BME), PMCSR D0.
   The endpoint MSI capability (0x50) is still disabled/unprogrammed because mode 0 creates no interrupt object.
4. Chip state before any driver action: MHI 0x00 = 0x100, MHISTATUS (0x48) = 0, MHICTRL (0x38) = 0,
   BHI at BAR0+0x100: version 2, BHI_INTVEC (0x120) = 0xFFFFFFFF, BHI_EXECENV (0x128) = 0 (PBL), status 0.
5. `nxpeach.c` in this folder is the current source (your round-3 code plus the owner's `LineGsiv` filter modes and
   `PciIrq*` report values). Its round-3 original is `nxpeach.c.r3`.
6. Firmware: `..\fw\peach\amss20.bin` (+ others). The owner's agent can copy any file you need to
   `C:\peach-stage1\fw\` on the phone. Stock BHI step (`..\..\live\wifi_android\seq.txt` lines 1726-1730, 1997-2001):
   BAR0 0x284/0x288/0x28c/0x294 writes, BHI_INTVEC=0, then 0x12c=0, IMGADDR high 0x10c=0 / low 0x108, IMGSIZE 0x110 =
   0x80000, IMGTXDB 0x118 = sequence id. DMA through the SoC SMMU is unproven under Windows (no IORT, Windows passes
   physical addresses; Android uses IOVA 0x18000000+ for this device, SIDs 0x1400/0x1401).

## Tasks
1. **Connect the MSI in the PCI function** (new mode, e.g. `ImsiMode=3`, default stays memory-only): KMDF
   `WdfInterruptCreate` on the PCI FDO for the granted message interrupt; map the DBI page 0x40000000 (4 KB,
   outside the device's resources; it is the hidden root port's config/DBI) and in the ISR read DBI 0x86C, W1C bit 18
   if set, count events. Log the endpoint MSI capability after connect (0x50/0x54/0x58/0x5c via GetBusData; expect
   enable, address frame+0x40, data 178) plus DBI 0x820/0x864/0x868/0x86C. The ACPI PMSI helper is no longer used.
2. **First BHI step as the delivery test** (separate mode, e.g. `ImsiMode=4`): follow Linux MHI `mhi_fw_load_bhi`
   and ath12k for this chip (sizes, sequence id, which part of amss20.bin is the PBL/SBL image, the 0x284-0x294 boot
   args if needed). Allocate a common buffer, copy the image from a file path in Parameters, program BHI with
   BHI_INTVEC = 0, and wait (bounded, e.g. 2 s) for the MSI or poll BHI_STATUS / EXECENV / MHISTATUS. Log every
   register and the ISR count. Expectation either way is informative: an MSI proves the line; a BHI error with no
   DMA proves the SMMU question. Explain how a failed DMA would show up and how to recover (the chip is reset by the
   next `pcie-once` boot). No other firmware stages yet.
3. Build with `build.sh` + `Package.ps1`, bump the version, keep ZwFlushKey/breadcrumbs, fail safely, undo the BHI
   state on stop if possible. Update `TEST.md`/`PLAN.md`.
4. Create `wifi\drv\done4` with a short summary, last.
