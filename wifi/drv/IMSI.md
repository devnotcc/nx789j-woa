# NX789J DesignWare internal MSI receiver

**Archived round-three experiment.** The owner found that dropping the PCI interrupt requirement prevented PCI.sys from starting Peach. Round four uses a Windows-assigned MSI through the MADT MSI Frame. Follow the current [TEST.md](TEST.md), which uses `peach-v2m-once`.

Peach's earlier BAR0 Unsupported Requests came from D3hot. The owner brought it to D0, assigned BAR2 and BAR0 and enabled memory space. The MHI length and BHI offset both read `0x100`, the window selector read `0x40000000`, and selecting `0x40000036` gave SoC version `0x40210200`. The probe now checks PMCSR in its PnP D0 callback before touching the BAR.

The Windows GITS_CTLR read at `0x16040000` produced an SError and WHEA bugcheck `0x124`. A readable ITS ID page did not predict accessible control registers. This is consistent with the earlier start hang, but the original failing call was never logged. The round-three UEFI app stages only the PMSI SSDT. It has no call to install a MADT ITS or IORT, even with the old flag present. Keep the old flag absent and never read `0x1604xxxx`.

## Design and implementation

| Piece | Round-three behavior |
| --- | --- |
| PCI PnP | The Peach FDO's `EvtDeviceFilterRemoveResourceRequirements` removes each interrupt descriptor, walking every alternative backwards. The BAR and other non-interrupt descriptors are left in place. It logs the removal count, checks the assigned list for BAR0 and BAR2 with zero interrupts, then checks their raw addresses against PCI config before mapping translated BAR0 in D0. The INF deletes stale MSI policy from 0.2 on this device. |
| Interrupt ownership | The SSDT defines `\_SB.PMSI` (`ACPI\NXPM0001`), with one exclusive level-high interrupt, initially GSIV 173, and the 4 KiB DBI aperture at `0x40000000` as a resource. The helper maps only that exact translated aperture. It logs a resource failure if ACPI arbitration rejects the range. The physical page is part of the PCIe controller and may overlap ECAM ownership on a different MCFG or a visible root port. On this setup MCFG starts at bus 1, whose access window starts at `0x40100000`. Verify the allocated resource rather than mapping an ungranted page. |
| Boot flag and target | `peach-imsi-once` is consumed by deletion and requires successful PCIe link/MCFG install. The app reserves one page of ACPI NVS below 4 GB and inserts its address into the SSDT's `MSAD` method, then corrects the checksum. The driver reads it through the helper's ACPI IOCTL. The NVS page stays reserved for the boot even after driver removal. |
| Driver binding | Two INF install sections bind the same KMDF service. The PCI FDO and ACPI helper each have their own context and registry phase. A wait lock pairs one D0 PCI function after a successful BAR/SoC read with one D0 helper after its OS-managed line is connected. An idle helper never accesses the controller before that proof. |
| Receive path | DBI `+0x820/+0x824` select the NVS target, bank 0 `+0x828` enables vector 0, `+0x82c` masks all others and `+0x830` is W1C. The driver checks all banks are inactive before adopting the shared receiver target. The helper ISR handles its pending bit, clears it and queues a DPC. The DPC dispatches each set vector bit and records a per-vector count. MSI is a notification. These bitmap counts can coalesce repeat messages. |
| Endpoint transmit | Explicit experimental mode 2 uses the PCI bus interface to verify the capability list and check MSI and MSI-X are disabled. It writes and verifies the 32-bit target at config `0x54`, data 0 at `0x58`, mask `0xfffffffe` at `0x5c`, then enables one message with MME zero at `0x52`. Each write must return its full byte count and match readback. No firmware or event source is started. |
| Stop/remove | The normal D0 pre-disable transition disables endpoint MSI, restores saved address/data/mask, then masks, disables and clears the receiver and zeros the target, all before OS line disconnect or BAR unmapping. Readback failure is reported. A surprise removal can make hardware inaccessible before teardown. In that case the ISR gate is cleared without MMIO and the log says the settings could not be verified. The sink remains reserved. |

Microsoft reserves the PCI capability list for PCI.sys. `SetBusData` is the normal PCI access interface, but writing standard MSI fields through it is **outside the Windows PCI driver contract**. Mode 2 implements the requested lab experiment. PCI.sys may reject or virtualize those writes, and the stop/cleanup invariant cannot be guaranteed if writes cease to work mid-session. The default mode 0 and receiver-only mode 1 avoid those capability writes. A sustainable implementation would need platform or PCI-bus support for iMSI-RX so the bus owns the capability. An upper filter can address resource-list timing, but it does not grant MSI programming ownership. [Microsoft PCI configuration-space rules](https://learn.microsoft.com/en-us/windows-hardware/drivers/pci/accessing-pci-device-configuration-space)

If the base WDF filter runs but Code 12 remains, compare BASIC/FILTERED/ALLOC lists and `RequirementsRemoved`. If the interrupt descriptors reappear in FILTERED, the fallback is an endpoint-specific upper filter which observes the completed `IRP_MN_FILTER_RESOURCE_REQUIREMENTS`, removes only interrupt descriptors from each returned alternative and passes the memory requirements onward. Verify it runs in the intended stack before retrying. The fallback has not been implemented here. If FILTERED is already memory-only and PCI.sys still refuses to start, adding a second copy of the same filter will not fix the PCI/arbiter decision. Keep Code 12 and the resource lists as evidence. [KMDF resource requirements](https://learn.microsoft.com/en-us/windows-hardware/drivers/wdf/modifying-a-resource-requirements-list)

## Candidate line and matching address

Upstream `sm8750.dtsi`, PCIe0 at `pcie@1c00000`, lists level-high `msi0..msi7` with DT SPI indices 141–148, followed by `global` at 140. GIC INTIDs and ACPI GSIVs add 32 to the DT SPI index. Therefore bank 0 vectors 0–31 have candidate GSIV **173**. The remaining banks have candidates 174–180. The stock phone DT lists `int_global_int` at SPI 140 (GSIV 172) and INTx at 149–152 (GSIV 181–184). The local piano DT lists the eight split lines. Stock does not prove which output is routed and made available to Windows on this unit. The SSDT claims only 173 because the probe enables only bank 0 and the global output can carry unrelated events. If a repeatable bank-0 event asserts only another line, confirm the source and ownership before changing the single ASL interrupt. [Upstream SM8750 PCIe0 node](https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/sm8750.dtsi#L5442) · [DesignWare Linux host driver](https://github.com/torvalds/linux/blob/master/drivers/pci/controller/dwc/pcie-designware-host.c)

iMSI-RX matches the incoming Memory Write TLP in the controller, on the PCIe side of the system AXI/TBU path. Linux's DWC driver documents that a matching write terminates in iMSI-RX and is never forwarded to AXI. In that path no SMMU translation or CPU-side store is needed. The page is a reserved sink in case the packet escapes interception. Reservation does not establish an SMMU mapping. A fabric fault, a missing bank status bit, or a wake/reset dependency warrants investigating the controller route while firmware and endpoint DMA stay off. [DesignWare target address selection](https://github.com/torvalds/linux/blob/master/drivers/pci/controller/dwc/pcie-designware-host.c)

## Owner-only line test before installing a driver

Use the one-shot SSDT boot in [TEST.md](TEST.md) to reserve the NVS page. Keep **both** `nxpeach` devnodes unbound. Use the already working `nxpeek` helper and the owner's `drivers\peek.py`. The steps use raw PCI config only in this isolated, unbound lab run. **First check Peach is present** with PnP on this boot, and again after any reboot. Check that its location is bus 1/device 0/function 0. Never read PCIe DBI, PARF or ECAM in a boot where it did not enumerate. Read only GICD, never the ITS.

1. Record the UEFI log's `NVS sink` and confirm it corresponds to this boot's successful PMSI SSDT install. Baseline the controller, endpoint and GIC:

   ```text
   python drivers\peek.py 40000000 40000020 40000820:5 40000834 40000840 4000084c 40000858 40000864 40000870 4000087c 40100000:2 40100010:4 40100044 40100050:5
   python drivers\peek.py 16000114 16000214 16000314
   ```

   Require RC ID `0x011c17cb`, EP ID `0x110e17cb`, MSI cap DWORD `0x030a7005`, endpoint BME off and all receiver bank enables and target registers zero. Save the mask, config and status snapshots. Require all candidate lines disabled, inactive and unpending in the GIC snapshots (mask `0x01fff000`). If that's false, stop the unhandled-line test and investigate ownership. The snapshot is a diagnostic guard, not a way to reserve a GIC line. Run the masked receive check and the unmask pulse with no concurrent PnP operations.

2. For the previously measured endpoint configuration only (PMCSR `0x000b`, command low half zero, both BAR pairs unassigned), use the known D0 and BAR template below. Verify both ranges are free and in the bridge window. If starting values differ, derive control writes from the saved low halves and leave Command BME clear. Wait for D0 before reading MMIO. If PMCSR or MHI does not read back plausibly, restore the endpoint config and stop.

   ```text
   python drivers\peek.py w:40100044=00000008 d:10000 40100044
   python drivers\peek.py w:4010001c=00000000 w:40100018=40300004 w:40100014=00000000 w:40100010=40400004 w:40100004=00000402
   python drivers\peek.py 40400000 40400028 40400038 40400048 40400128
   ```

3. Substitute the logged 8-digit NVS address for `SINK` **in both writes**. The receiver remains masked. Program the endpoint while MSI is disabled, then enable the one message. Confirm every readback. If any write fails, run cleanup immediately.

   ```text
   python drivers\peek.py w:4000082c=ffffffff w:40000830=00000001 w:40000824=00000000 w:40000820=SINK w:40000828=00000001
   python drivers\peek.py w:40100054=SINK w:40100058=00000000 w:4010005c=fffffffe w:40100050=030b7005
   python drivers\peek.py 40000830 40100060
   ```

   A spontaneous bank-0 status bit is enough. For one optional stimulus, stock `trace.txt` line 3136 writes `0x200` to MHI `MHICTRL` (`+0x38`, M0 request). Only consider that single write if this boot has an independently safe READY MHI device (MHISTATUS Ready bit 0 is set, SysErr bit 2 is clear, state `[15:8]=1`, BHI offset `0x100`, and BHI EE is AMSS `2` or WFW `4`) and no other driver or ring user. Keep BME clear. With PBL/SBL, a device needing rings, or a missing READY state, skip the stimulus. The cold no-firmware device may have no safe way to emit a message at this stage. M0 without a configured event path is not a guaranteed interrupt. Don't program ring pointers, start firmware, or force BME to manufacture a result. [Linux MHI register definitions](https://github.com/torvalds/linux/blob/master/drivers/bus/mhi/common.h)

   ```text
   python drivers\peek.py w:40400038=00000200 d:10000 40400048 40000830 40100060
   ```

4. Proceed only if `0x40000830 & 1` is set and the candidate GIC bits are still disabled, inactive and unpending. Pulse the receiver unmask, capture, then remask and W1C in the same call. Set the endpoint MSI enable back to zero immediately afterward. A new pending bit between the masked and unmasked samples, tied to status bit 0 and ceasing to assert when cleared, is evidence for the line. Check bit 13 for GSIV 173 and bit 12 for GSIV 172. Bits 14–20 are other MSI candidates; 21–24 correspond to the stock INTx lines. Since the GIC lines are disabled, an active bit is unexpected and warrants stopping. A pending bit may remain latched at the GIC after deassertion. Do not write GIC registers to clear it. If no bank status bit appeared, or bank status appeared without a GIC delta, preserve the snapshots. The former is inconclusive about routing, and the latter proves a capture in the RC but leaves SPI routing or the GIC view open.

   ```text
   python drivers\peek.py 16000114 16000214 16000314 w:4000082c=fffffffe 16000214 16000314 40000830 w:4000082c=ffffffff w:40000830=00000001 16000214
   ```

5. Cleanup on every path. Disable endpoint MSI first (`w:40100050=030a7005` for the stated snapshot), restore saved address/data/mask, then mask and disable receiver bank 0, acknowledge status bit 0 and restore the zero receiver address and saved mask. For the expected zero start target, the receiver portion is:

   ```text
   python drivers\peek.py w:4000082c=ffffffff w:40000828=00000000 w:40000830=00000001 w:40000820=00000000 w:40000824=00000000 40000820:5
   ```

   Restore the previously saved receiver mask after the bank is disabled. On the PCI side clear MSE before restoring both BAR pairs and then restore saved Command and PMCSR, D3hot last if that was the starting state. Verify restored config and receiver readback before PnP rescans or driver install. If a run hangs or state cannot be read back, use the owner's known fallback and omit the flags on the next boot.
