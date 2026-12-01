# Round 2: hardware results for stage 1, and two blockers to solve

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done2` (last step, also if blocked).

## What was run on the phone (2026-11-29/30)
Captures are in `captures\` (boot1 = tables off, boot2 = ITS tables on). Full log: `..\..\PLAN.md` (entries from
2026-11-29 16:40 on).

1. **UsbHostPeach.efi works.** Installed as the normal boot app. One change by the owner's agent: the stock
   BDF-to-SID writes were added to the PCIe sequence (`..\..\drivers\pcie_gen.py`: PARF 0x2000 table cleared,
   0x2C00 = 0, 0x2054 = 0x01000100), rebuilt as `UsbHostPeach.efi` (sha 41951682...; your original is
   `UsbHostPeach.efi.chatgpt`).
2. **Boot 1 (PCIe on, tables off):** OK; chip enumerates, USB and network fine.
3. **Boot 2 (PCIe on, MADT ITS + IORT):** Windows boots, UFS/USB/network fine; `check_acpi.py` accepts the runtime
   tables (`captures\boot2`).
4. **nxpeach in boot 2:** after trusting the test cert, `pnputil /add-driver /install` -> setupapi's last line is
   "Starting device" -> **hard hang**, no bugcheck (Kernel-Power 41 BugcheckCode 0), no dump. The driver's registry
   report was lost because the hive was not flushed (the cert store changes were lost too).
5. nxpeach now calls `ZwFlushKey` after every report and logs `step-*` breadcrumbs before each hardware touch
   (`nxpeach.c`; your original is `nxpeach.c.chatgpt`). Not yet run with ITS tables.
6. **PCIe on, tables off, nxpeach installed:** code 12, problem status 0xC0000018. The requirement list
   (cfgmgr32, `..\..\tools\win\logconf.ps1`) is BAR0 2 MB + BAR2 32 KB (both 64-bit non-prefetchable) + 32 MSI
   descriptors. Setting `MSISupported=0` in Device Parameters is ignored (the chip's Interrupt Pin is 0). So without an
   MSI controller in ACPI the driver can never start; the conflict is the interrupt arbiter, not memory. TEST.md's
   expected `probe-no-msi` path does not exist on this platform.
7. **Manual BAR test with nxpeek** (no driver; the agent wrote the endpoint's BAR0 itself through ECAM, set Memory Space
   Enable, read, then restored): every memory read returns `0xFFFFFFFF`, no hang. Each read sets the endpoint's
   DevSta Unsupported Request Detected (0x40100078: 0x0010_2810 after clearing -> 0x0019_2810), and the root port's
   secondary status has Received Master Abort (0x4000001C bit 29). So the **endpoint answers Unsupported Request**.
   Tried: BAR0 at 0x40400000 and 0x41000000, with and without an extra identity MEM iATU region (region 2 at
   0x40001400, 0x40300000-0x43FFFFFF; disabled again); BAR0 at 0x01000000 with CPU address 0x41000000. Android programs
   only one CFG0 iATU region (`..\..\live\wifi_android\seq.txt`, `msm_pcie_cfg_bdf`), so MEM is passthrough there.
   Endpoint config: PM D0 (0x44 = 0x8), MSI cap at 0x50 (0x030A: 32 vectors, 32-bit address, per-vector mask),
   PCIe cap at 0x70, ext caps AER, Secondary PCIe, TPH, LTR, L1SS. Root port command 0x00100007, memory window
   0x43F04030.

## Tasks
1. **Why does Peach answer Unsupported Request to memory reads in its BAR?** Find what pci-msm (`..\..\re\pcie\`
   disassembly, `seq.txt` trace) or ath12k / the piano patches do between link-up and the first BAR access that our
   UEFI sequence lacks (compare `..\..\tools\usbhost\PcieSeq.h` and `..\..\drivers\pcie_link.py` against `seq.txt`).
   Candidates to check, not conclusions: PARF/DBI settings applied after link-up (`msm_pcie_oper_conf`,
   `msm_pcie_config_controller` writes such as 0x3c/0x78/0x80/0x88/0x98), inbound iATU or BAR masks on the RC, TLP
   attributes, a chip-side wake or reset step. Give an ordered list of register writes to try from Windows with the
   existing `..\..\drivers\peek.py` (format `w:ADDR=VAL`, reads `ADDR[:COUNT]`), most likely first, each with its
   evidence, plus the read that proves success (for example a plausible BAR0+0x3278 or MHI register value). Writes
   must be limited to PCIe0 PARF/DBI/iATU and the endpoint's config space; no GCC, RPMh or PMIC writes.
2. **Why did the driver start hang with the ITS tables?** With task 1's finding, the BAR read is probably not it
   (all-ones is handled). Assess whether Windows can use the ITS at 0x16040000 from EL1 here (GITS_CTLR/TYPER/IIDR,
   GICR LPI support, hypervisor ownership) and how to check that safely before connecting an interrupt: for example
   read-only register reads from Windows with peek.py, or a UEFI-side check logged to the ESP. List the exact reads
   and how to interpret each value. Then propose the next driver test step by step, with a breadcrumb before
   `WdfInterruptCreate`/connect if useful, and any nxpeach change needed (build it with `build.sh` and
   `Package.ps1`).
3. Update `PLAN.md`/`TEST.md` where stage 1 assumptions were wrong (the `probe-no-msi` path; the UEFI-shell launch,
   since the owner's agent installs the app as `\EFI\nx\UsbHost.efi` and arms `pcie-once`/`peach-msi-once`).
4. Create `wifi\drv\done2` with a short summary, last.
