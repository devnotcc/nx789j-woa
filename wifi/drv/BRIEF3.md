# Round 3: interrupts without the ITS (DesignWare internal MSI), and nxpeach start

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other agent
runs every test. Finish by creating `wifi\drv\done3` (last step, also if blocked).

## Results of your round 2 (2026-11-30)
1. **BAR "UR" solved.** Windows leaves the driverless chip in **D3hot** (EP `0x44 = 0x0b`); D3hot must answer memory
   reads with UR. After `w:40100044=8` (D0), BAR2 `0x40300004`, BAR0 `0x40400004`, Command `0x402`: no URD, BAR0+0x00 =
   0x100, +0x28 = 0x100, window reg 0x3278 = 0x40000000; window 0x40000036 then BAR+0x80000 = **0x40210200** (SoC major 2,
   minor 0 = peach v2.0). So BAR access and the window mechanism in nxpeach are right; the PnP D0 path will power it.
2. **The ITS is not usable from Windows.** Read-only checks: GICD PIDR2 0x30, GICD_TYPER 0xf96b011f (LPIS=1), GICR0
   TYPER PLPIS=1, GITS PIDR2 (0x1604ffe8) = 0x30. Then **reading GITS_CTLR (0x16040000) raised an SError: bugcheck
   0x124 WHEA_UNCORRECTABLE_ERROR**, CPER section 0 address 0x16040000 (minidump `..\..\live\wifi1\crash\`). The control
   page is blocked at EL1 (hypervisor stage 2 most likely). This is almost certainly the round 1 hang: the HAL touches
   the ITS when the first MSI is allocated/connected. **The ITS route is dead; drop MADT-ITS/IORT (keep the code, never
   default it on).**
3. **DesignWare internal MSI receiver (iMSI-RX) is present and writable** in DBI (= ECAM root at 0x40000000): reads
   0x820..0x840 all 0 at boot; `0x820` (MSI_CTRL_ADDR_LO) and `0x828` (INT0_ENABLE) accept writes and read back (restored
   to 0). Mainline `sm8750.dtsi` pcie0 lists interrupts `msi0..msi7 = GIC SPI 141..148` (level high) and `global = SPI 140`
   (from a summary of the file, **not verified byte-for-byte**; the stock Android DT on this phone lists only
   `int_global_int` 0x8c=140 and INTx a..d = SPI 149..152, see `..\..\dt\live.dts` pcie@1c00000). So SPI 141 -> GSIV 173
   is the expected line for vectors 0..31 of controller 0.
4. Hazard learned: any access to 0x40000000.. or 0x01c00000.. in a boot where PCIe0 was not brought up hangs the bus
   (ZTE memory-dump mode). Your test steps must check the chip is enumerated first.
5. Endpoint MSI cap at 0x50: `0x030A7005` -> 32 vectors capable, **32-bit address only**, per-vector masking.

## Tasks
1. **Interrupt design without ITS** (write `IMSI.md`):
   - nxpeach removes the MSI/interrupt descriptors from its resource requirements
     (`EvtDeviceFilterRemoveResourceRequirements` / IRP_MN_FILTER_RESOURCE_REQUIREMENTS) so PnP starts it with BAR0 +
     BAR2 only. Say what happens if Windows insists (fallback: an upper filter).
   - The SPI is delivered through a **separate ACPI device** in a small **SSDT** installed by the UEFI app behind a new
     one-shot flag `\EFI\nx\peach-imsi-once` (no MADT/IORT change): e.g. `\_SB.PMSI`, `_HID "NXPM0001"`, `_CRS` with
     `Interrupt(ResourceConsumer, Level, ActiveHigh, Exclusive) {173}` (consider listing 173..180, or 172 if the
     summary is off by one; justify). Provide the ASL, the compiled AML as a C array (iasl is in WSL), and the
     `PeachAcpiUefi.h` change that installs it, as a patch for the owner's agent to apply via `stage_uefi.py`.
   - The same `nxpeach.sys` binds both devices (two INF sections) and shares state, or give a better split.
   - Driver programs: DBI 0x820/0x824 = a 32-bit DMA-safe address (e.g. inside a common buffer below 4 GB, or a
     reserved page; explain why the RC intercepts it before SMMU), 0x828 enable, 0x82c mask, 0x830 status (W1C); the
     endpoint MSI cap (address, data base 0, Multiple Message Enable, mask bits, MSI Enable) through
     BUS_INTERFACE_STANDARD SetBusData. ISR on the PMSI device reads/clears 0x830 and queues a DPC per vector.
   - Map DBI physical 0x40000000 (4 KB) in the driver; it is outside the PCI device's resources. Note any conflict risk.
2. **A safe way to prove the line number before the driver work**: a test the owner's agent can run with
   `..\..\drivers\peek.py` (writes limited to DBI and endpoint config, plus at most a documented MHI register write
   that stock also performs, e.g. an MHI reset/state request that makes the device raise its BHI/intvec MSI) and read
   GICD_ISPENDR/ISACTIVER for SPI 140..152 (`0x16000200 + 4*(intid/32)`, read-only) plus 0x830 status. Assume GICD reads
   are safe (they were); never touch 0x1604xxxx.
3. **nxpeach 0.3**: implement task 1 behind modes like round 2 (default: memory only, no interrupt), build with
   `build.sh` and `Package.ps1`. Keep ZwFlushKey and breadcrumbs. The driver must leave DBI MSI registers and the
   endpoint MSI cap disabled on stop/remove.
4. Update `TEST.md` (steps with the new flag, chip-enumerated check first, undo) and `PLAN.md`.
5. Create `wifi\drv\done3` with a short summary, last.
