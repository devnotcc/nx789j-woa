# Task: Windows 11 ARM64 Wi-Fi driver for Qualcomm "Peach" (17CB:110E), stage 1

You looked at this before (`..\FINDINGS.md`, `..\done`) and were blocked because the chip was not visible to
Windows. That is now solved: **the chip enumerates in Windows**. Your job is to start the driver.

## Rules (hard)
- Write ONLY inside `C:\zte\woa-redmagic\wifi\drv\`. Read anything under `C:\zte\woa-redmagic\`; modify nothing
  outside `drv\` (copy files you want to change).
- Do NOT connect to, flash, reboot or write to the phone (no adb, fastboot, EDL, SSH). Another agent owns the phone and
  will run your builds. Never propose writing XBL, ABL, TZ, modem or any other firmware partition.
- No account sign-ups, purchases, or publishing. The firmware files in `..\fw\` are proprietary: do not upload them
  anywhere.

## Verified facts (measured on the device, 2026-11-29)
- Endpoint: `PCI\VEN_17CB&DEV_110E&SUBSYS_110E17CB&REV_01`, class 028000, BAR0 = 2 MB 64-bit memory. Windows shows it
  as "Network Controller", code 28. It is `peach_v2` (Android: `qca_cld3_peach_v2`).
- Windows reports InterruptSupport = MSI + MSI-X only (no line-based), max 32 messages.
- **The firmware's MADT has GICD (v3) and GICC entries only: no GIC ITS entry, no MSI frame. There is no IORT.** So
  today Windows has no way to give this device an interrupt. Android's PCIe0 uses the ITS at `0x16040000` with
  `msi-map` / `iommu-map` translating requester IDs 0x0000/0x0100 to 0x1400/0x1401 (check `..\..\dt\live.dts` and
  `..\..\live\piano.dts` yourself).
- The DesignWare root port is hidden from Windows (exposing it gave code 12), so ACPI `PCI0` starts at bus 1.
  ECAM base 0x40000000, MMIO window 0x40300000-0x43FFFFFF.
- Before Windows starts, our UEFI app powers the chip, trains the link (Gen x1) and installs an MCFG:
  `..\..\tools\usbhost\UsbHost.c` (`PcieUp`, `InstallMcfg`, `PatchPciBus`), sequence generator
  `..\..\drivers\pcie_gen.py` / `pcie_link.py`. The same UEFI app can install or replace ACPI tables.
- SMMU behaviour for PCIe DMA under Windows is untested. Treat DMA as unproven.
- History and hardware notes: `..\..\PLAN.md`.

## Material
- Stock firmware for this exact phone: `..\fw\peach\` (`amss20.bin`, `phy_ucode20.elf`, `aux_ucode20.elf`,
  `regdb.bin`, `bdwlan.e*`; the files without "20" are for v1). The board ID is not known yet; the chip reports it
  over QMI.
- Linux reference: `..\..\refs\Project-WyUEFI\patches\linux\7.3\` (0078 ath12k piano adds Peach 0x110e; 0059, 0060,
  0096 PCIe and power sequencing). ath12k base source is in WSL `~/kernel/gki/common/drivers/net/wireless/ath/ath12k`
  (6.6, older than the patches; fetch the matching upstream version to read if needed). Check licences before reusing
  code.
- Build ARM64 Windows kernel drivers with `..\..\drivers\build.sh` (WSL clang-19 + lld-link, NuGet WDK/SDK in
  `..\..\sdk\pkg`, needs `drivers\loadcfg.c`). Signing: `..\..\drivers\sign.ps1`. The phone has test signing on.

## Deliverables (in `wifi\drv\`)
1. **Interrupts first.** The exact ACPI changes Windows on ARM64 needs to deliver MSI from this device: MADT with a
   GIC ITS entry and an IORT (ITS group, PCI root complex, ID mappings, and SMMU node only if required). Provide
   binary tables or a C table builder that can drop into the UEFI app, plus a checker script. Say what can go wrong
   (in particular anything that could stop Windows booting or break UFS/USB) and keep it behind a one-shot switch.
2. **Probe driver** `nxpeach` (KMDF, or WDM if KMDF cannot be built with this kit; say which), INF bound to
   `PCI\VEN_17CB&DEV_110E`: map BAR0, read the chip/SoC version registers the way ath12k does (including the BAR
   window mechanism), report which interrupt resources Windows granted, connect them, allocate a DMA common buffer.
   Log results to the service's registry key so they can be read over SSH. No firmware download in this step. It must
   build with the kit above and fail safely (no bugcheck if a resource is missing or reads return all ones).
3. **Plan** (`PLAN.md`): the stages from there to a working station (MHI boot with `amss20.bin`, QRTR/QMI, board data,
   CE/HTC/WMI, data path, WiFiCx), what is reused from ath12k, honest effort and the biggest risks. If you see a
   materially shorter route than writing a WiFiCx driver, say so with evidence.
4. `TEST.md`: exact steps for the owner's other agent to run on the phone, what output to send back, how to undo.
5. When finished, create `wifi\drv\done` with a short summary. Create it LAST. If blocked, still create it and say why.
