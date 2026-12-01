# Peach v2 BAR decode and interrupt diagnosis

**Archived round-two notes.** The owner resolved BAR UR by moving Peach from D3hot to D0. The ITS control-page read caused a WHEA `0x124`. Do not run the ITS reads below. The current design and owner procedure are in [IMSI.md](IMSI.md) and [TEST.md](TEST.md).

## What the captures establish

The endpoint accepts Configuration TLPs at segment 0, BDF `01:00.0`. For the manual memory tests, its PCIe Device Status gained Unsupported Request Detected and the root bridge gained Received Master Abort. This is strong evidence that the request reached the endpoint path and failed its memory decode or internal target. Config-space reachability, D0 in PMCSR, and LTSSM L0 say little about the endpoint's internal BAR target or clocks. The exact cause of UR remains open. Three previous address layouts and the explicit MEM iATU experiment make an address-only routing fix less likely.

| Evidence | Implication |
| --- | --- |
| Stock `live/wifi_android/seq.txt` lines 1716–1725. Endpoint BAR2 `0x40300004`, then BAR0 `0x40400004`, then Command `0x0402`; MSI setup and Command `0x0406` follow. | Assign both 64-bit BAR pairs before setting Memory Space Enable. The failed manual test only assigned BAR0. The trace shows the order but cannot establish that BAR2 is mandatory. |
| Stock lines 1726–1730. First captured BAR writes are `cnss_mhi_write_reg` to BHI registers. The trace records writes. | No separate endpoint BAR wake or reset write is visible before BHI. The TCSR window access seen later during radio initialization is unnecessary for the initial MHI check. Earlier BAR reads are not visible in the trace. |
| `re/pcie/pci.dis` `msm_pcie_config_controller` at `bf9c` calls CFG0 setup, updates DBI `0x70c` and `0xb40`, and conditionally sets bridge `0x3c[17:16]` and RC DevCtl error-enable bits. `pcie_link.py` keeps these writes. | `PcieSeq.h` already emits `4000070c=9b909000`, `40000b40=14`, `4000003c=000300ff`, `40000078=0010581f`, and the earlier PARF address-window writes. Read them back before treating them as missing. |
| `msm_pcie_oper_conf` at `c558` selects RC DBI vs the endpoint's config aperture and merges config field writes. `pcie_link.py` stops at the first late RC `+0x184` write. | Much of the omitted sequence is normal Linux PCI enumeration and capability policy. At `+0x80` the trace changes Link Control, at `+0x98/+0xa0` Device/Link Control 2, and at `+0x184` (RC) / `+0x204` (EP) L1 Substates Control 1. `+0x88/+0x8c` are Slot Control/Status and Root Control/Capabilities. |
| The trace uses only outbound CFG0 iATU, and no late inbound iATU writes precede BHI. Android later writes RC BAR0 `0x40800004`, outside its downstream window. | RC inbound iATU/BAR mask setup is a poor explanation for CPU-originated downstream reads. The RC BAR allocation is not the endpoint BAR. Compare its actual decode for an overlap before changing it. Avoid writing the Linux root header, altering the Windows CFG0/CFG1 windows or copying BAR sizing writes on a running PCI bus. |
| `0096-EXTERNAL-pcie-qcom-piano-reset-and-clock-order.patch` changes controller reset sequencing, CLKREQ and PARF power setup. Stock later sets PARF `+0x20` bit 5 around a live MHI operation (lines 2581–2596). | Holding L0 is a useful diagnostic if the PCIe clocks or power state differ. The late stock operation is not evidence of a mandatory pre-BAR wake. PARF `+0x2c48` was deliberately omitted because Windows does not set up the corresponding CESTA path. Do not replay it by itself. |

The failed test's endpoint DevCtl low half `0x2810` differs from stock `0x281f` only in the four error-reporting enables. MPS, MRRS, Relaxed Ordering and No Snoop match. Enabling AER reporting offers no decode mechanism and could introduce an extra error-interrupt path. ath12k enables PCI memory, sets bus master and maps BAR0 before its initial SoC version read. Its later wake hook goes through MHI. The test below deliberately keeps BME clear to avoid device-originated DMA while the platform translation is unproven. A failed test cannot rule out an undocumented Peach readiness dependency. [ath12k PCI core](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/ath12k/pci.c) · [ath12k Wi-Fi 7 PCI probe](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/ath12k/wifi7/pci.c)

## Owner's ordered Windows BAR tests

Use a fresh PCIe-only boot, with no Peach driver installed, and the existing `nxpeek` service and `drivers\peek.py` on the owner's host. Keep the visible BDF fixed at `01:00.0`. The following are isolated tests, with only PCIe0 and endpoint-config writes. Verify or substitute the captured values before issuing writes. Raw PCI config writes bypass Windows PCI ownership, so keep the test device unbound, use a known free aperture, and restore the saved values before any PnP rescan or driver install. Stop if another device owns either range, MSI is already enabled or endpoint Bus Master Enable is already set. Do not set BME, assert reset, start firmware or write BAR MMIO.

1. **Match stock BAR allocation with MSE last.** Save the starting config and link state. The root window should encompass `0x40300000–0x405fffff`. Verify root BAR0 and any other assigned ranges do not overlap. Interpret endpoint `+0x44[1:0]` as PM state and require D0. The BAR-pair snapshot includes both high halves.

   ```text
   python drivers\peek.py 40000004 40000010:6 40000078 40000080 40000728 4000072c 40100000:2 40100010:4 40100044 40100050 40100078 40100080
   ```

   The following literal example assumes endpoint Command is initially `0x0000` or `0x0400`. If other bits are set, derive the first value as the saved low half with bits 1 and 2 clear, and the last value as that result OR `0x0402`. Write zero in the upper Status half to avoid clearing its W1C fields. Check both pairs and Command in the output before touching the aperture.

   ```text
   python drivers\peek.py w:40100004=00000400 w:4010001c=00000000 w:40100018=40300004 w:40100014=00000000 w:40100010=40400004 w:40100004=00000402 40100010:4
   ```

   Use the read below after this and every subsequent change. For clean attribution, first clear only the existing endpoint URD and RC Received Master Abort flags if set. For EP `+0x78`, write `0x00080000 | (saved & 0xffff)` (example `w:40100078=00082810`). For RC `+0x1c`, write `0x20000000 | (saved & 0xffff)` (example `w:4000001c=20000000` only if the saved lower half is zero). These flags are W1C and are intentionally cleared, not restored.

   ```text
   python drivers\peek.py 40400008 40100078 4000001c
   ```

   A stable, plausible MHI version at `+0x08`, with no fresh URD or master abort, is the first positive result. If it passes, read MHI length, BHI offset, MHI status and the Peach window selector without writing them. A reasonable nonzero length/version, a DWORD-aligned BHI offset within BAR0 (stock first BHI write at `+0x288` is consistent with base `+0x200`), and no fresh UR flags corroborate the decode. A selector of zero alone is inconclusive. If MHI version fails, clear the flags again and try `40403278` separately with the same status reads to distinguish per-register behavior.

   ```text
   python drivers\peek.py 40400000 40400008 40400028 40400048 40403278 40100078 4000001c
   ```

2. **Check L0 and suppress link sleep only if the snapshot makes it relevant.** With both BARs assigned, compare `40000728` LTSSM (L0 is `value & 0x3f == 0x11`) and `4000072c` link-up (bit 4) at the failed read. Read `01c00020 40000080 40100080 40000184 40100204`. If Link Control ASPM bits 1:0 or the endpoint Clock Power Management bit 8 are on, save both low halves and clear just those bits before the same read. Write each low half with the upper half zero. Root mask `~0x0003`, endpoint mask `~0x0103`. For example, with stock low halves `0x004b` and `0x0043`:

   ```text
   python drivers\peek.py w:40100080=00000040 w:40000080=00000048 40000728 4000072c
   ```

   Check capability headers before touching L1SS. If a separate L1SS comparison is needed, verify ext capability ID `0x001e` at RC `4000017c` and EP `401001fc`; clear only bits `3:0` in Control 1 at RC `40000184` and EP `40100204` (stock example `w:40000184=40df4600 w:40100204=40df0000`). If the link still seems to enter L1 and PARF `+0x20` is the captured zero value, separately test the stock L1 inhibitor `w:01c00020=00000020`; preserve unrelated bits if nonzero. Restore all changed values after each A/B run.

3. **Rule out the different bridge memory-window layout.** The stock downstream window `0x40504030` covers both BARs. With both assigned, nothing else downstream, and RC `+0x20` saved, try just the stock window and repeat the same reads. Restore the original root window immediately afterward. The previous wide window should already cover the addresses, so this is a lower-priority discriminator.

   ```text
   python drivers\peek.py w:40000020=40504030
   ```

4. **Check remaining controller differences without replaying unrelated state.** Read `4000070c 40000b40 4000003c 40000078 01c00350:4 01c00634:2 40001000:7 40001200:7`. If DBI `0x70c` or `0xb40` differs from the programmed values, capture the discrepancy and verify its origin before adopting a one-register A/B on the owner's known-good path. The generator already emits the two writes shown below. Do not replay them as a batch or rerun the CFG iATU setup from Windows. Link policy changes should be compared with the recovery path available.

   ```text
   w:4000070c=9b909000
   w:40000b40=00000014
   ```

After all probes, disable MSE before restoring saved endpoint BAR highs/lows, then restore the saved Command low half (upper half zero). Restore any changed root/L1 registers with their saved values, using the same control-only writes for mixed status/control registers. Send each phase's before/after snapshots and individual read/UR result. If the paired BARs and steady L0 still give endpoint UR, stop changing routing and capture the stock endpoint config/early BAR reads and preboot-vs-Windows power state for comparison. No allowed PCIe0 config write in the trace provides a known chip-side fix.

## ITS visibility and ownership

The actual ITS-enabled boot reached Windows with UFS and USB working. That rules out a reproducible early boot failure on that run. It does not show that Windows exercised its ITS MSI allocation or connected a Peach ISR. The stock trace contains real `its_send_single_command` writes to offset `0x88`, so Android uses an ITS in this capture. The preceding MSI PCI config message address is `0x18000040`, not the physical translator address `0x16050040`. The stock IOMMU geometry starts at `0x18000000` and reserves an MSI page, so this looks like an MSI IOVA with matching page offset `0x40`. The write trace does not expose the actual page mapping or DeviceID. The owner's UEFI now sets the stock BDF-to-SID table entry. It still does not establish Windows's ability to use that interrupt path or an SMMU mapping for the 32-bit endpoint's doorbell.

Gunyah is present in the phone's boot history. No capture establishes who owns the physical ITS when Windows starts, or whether Windows sees a passthrough or emulated register frame. Use the exact read-only checks below in a driver-free ITS boot. Do the read of one new block at a time, starting with the known GICD, then the boot CPU GICR, then ITS PIDR2. `nxpeek` maps physical space from a Windows kernel driver, so a successful read is evidence for the address in Windows's EL1 view. `DEAD0000` is nxpeek's mapping failure sentinel. A blocked transaction or external abort can still hang the system. Use the normal tile and one-shot flags with the recovery path available. A UEFI read may be useful with a mapped Device region and a recovery path, but record CurrentEL and keep its result separate from Windows. EL2 access cannot establish EL1 access.

| Read arguments to `python drivers\peek.py` | Interpretation |
| --- | --- |
| `1600ffe8 16000004` | GICD PIDR2 architecture nibble `[7:4]` should be 3 or 4. GICD_TYPER bit 17 indicates LPI support. This is general capability, independent of the ITS. |
| `16080008:2` | GICR_TYPER low bit 0 is PLPIS. High half is affinity, expected `0x00000000` on this redistributor. Valid, stable zero in the low half would mean no PLPIS. |
| `1604ffe8` | GITS_PIDR2 architecture nibble should be 3 or 4. All ones, all zeroes, sentinel or failure warrants stopping at this block. |
| `16040000 16040004 16040008:2` | GITS_CTLR bit 0 is Enabled, bit 31 Quiescent. Disabled plus quiescent is a legitimate idle state. GITS_IIDR should identify a stable nonzero implementer in low 12 bits. GITS_TYPER low bit 0 advertises physical LPIs. DeviceID width is `((low >> 13) & 31) + 1`, which must be at least 13 bits for `0x1401`. EventID width is `((low >> 8) & 31) + 1`, which must cover the intended message data. |
| `160c0008:2 16100008:2 16140008:2 16180008:2 161c0008:2 16200008:2 16240008:2` | Other seven GICR_TYPER addresses from the captured MADT. PLPIS should be set on target PEs, with affinity high halves `0x100,0x200,0x300,0x400,0x500,0x10000,0x10100`. Split reads of these static 64-bit IDs suffice. |
| `16040080:2 16040088:2 16040090:2` | Optional queue snapshot once the above is credible. CBASER high bit 31 is Valid. CWRITER and CREADR contain byte offsets into that queue. CREADR bit 0 indicates Stalled. An idle queue can have equal offsets, and one unequal snapshot may just capture activity. Stable unequal offsets plus Stalled supports a command-queue issue if the queue is valid. DWORD pairs are diagnostic snapshots and are not atomic. |
| `16080000` (then GICR base `+0` on target CPUs) | GICR_CTLR bit 0 is EnableLPIs. A zero in a driver-free boot need not be wrong. Re-read after a healthy mode 1 start if needed. |

Do not read or write `GITS_TRANSLATER`, change GIC registers, or replay stock MSI register values. A readable frame does not establish ownership, command-queue writability, interrupt remapping, or endpoint delivery. Enabled from a driver-free boot could reflect HAL initialization, firmware or a hypervisor. Compare the queue state in otherwise identical baseline and ITS boots, and if the enabled boot still hangs or shows a stall, preserve boot logs and identify which layer owns ITS setup before changing ACPI. [Arm GICv3/v4 architecture specification](https://developer.arm.com/documentation/ihi0069/latest/) · [Linux GICv3 register definitions](https://github.com/torvalds/linux/blob/master/include/linux/irqchip/arm-gic-v3.h)

After a healthy mode 1 start, an optional read-only config snapshot is `40100050 40100054 40100058 4010005c`. If `+0x50` is the same MSI capability and its Message Control Enable bit is set, the 32-bit MSI address is at `+0x54`, 16-bit data at `+0x58`, and the per-vector mask at `+0x5c`. Compare the reported target against the direct translator address. A different address could be an IOVA or platform alias. If PCI chose MSI-X, these MSI registers will not describe that route. Leave the MSI-X table alone while BAR decode is under investigation.

The old probe performed BAR access and DMA allocation before KMDF connected interrupts. Its all-ones path returns early, so if PCI assigned a BAR and returned the same all-ones value as the manual test, the old code would never reach its interrupt connection. PnP/PCI/HAL may still allocate and program MSI or MSI-X before the first probe callback, including accesses by the PCI bus driver. An OS-assigned aperture or power state can differ from the raw test, so a BAR-side hardware hang also remains possible. The old last SetupAPI line cannot distinguish these stages. The new default run keeps the MSI requirement but uses no WDF interrupt objects, mapped BAR or DMA, then adds those one at a time as described in [TEST.md](TEST.md).
