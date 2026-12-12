# Round USB-1: phantom bus resets on the phone's USB device port (Windows, ufxsynopsys)

Research + small-code round for Gemini (Antigravity). Work style as in the touch/Wi-Fi rounds: small steps, write `done-1`,
`done-2`, ... into this folder the moment a step is finished or you stop for any reason; a `TEST.md` section per thing to
test. Do not wait for permission between steps. Test results come back in `RESULTS.md` (written by Claude).

## Hard rules
- Write ONLY inside `C:\zte\woa-redmagic\ui\usbreset\`. Read anything under `C:\zte\woa-redmagic\`.
- Do NOT connect to the phone or the PC's USB devices (no SSH/adb/EDL, no `ssh nx*`, no running nxlink/nxlinkpc, no
  pnputil). Claude builds, signs, installs and tests on the phone.
- Never touch firmware partitions, boot images, UEFI, the ESP. No PMIC/RPMh/TLMM/GIC access in anything you write.
- Anything that changes behaviour must be OFF by default (registry switch) so today's working link is unchanged.
- Cite every claim: file + line (DTS/DSL/source) or file + function + offset (disassembly).

## Setup (verified)
- Phone: NX789J (SM8750), Windows 11 ARM64 26100, under the Gunyah hypervisor. USB-C port in **device (function) mode**
  to a PC: `ACPI\QCOM0C8B\0` "Synopsys USB 3.0 Dual-Role Controller" (inbox `UrsSynopsys` -> `urscx01000.sys`) ->
  `URS\VEN_QCOM&DEV_0C8B&FUNCTION` (inbox `ufxsynopsys.sys` on `ufx01000.sys`) -> `USBFN\GENERICUSBFN` (genericusbfn).
  Copies of `ufxsynopsys.sys`, `ufx01000.sys`, `urscx01000.sys` from the phone are in `ref\` (Microsoft binaries:
  analysis only, never redistribute). Live DSDT: `C:\zte\woa-redmagic\live\live_dsdt.dsl` (QCOM0C8B at line ~261) and
  `live\dsdt_urspld.dsl`, `live\dsdt_ucsi.dsl`. ACPI patches are applied by the UEFI boot app (`tools\usbhost\`).
- USBFN config: `HKLM\SYSTEM\CurrentControlSet\Control\USBFN` (VID 1209 PID 8751, configuration `NxLink`, one
  GenericUsbFn interface with 2 bulk endpoints). Device descriptor seen by the PC: bcdUSB **0x0210**, high speed.
- Link software: phone `tools\nxlink\phone\nxlink.cs` (service; GenericUsbFn IOCTLs, logs bus events), PC
  `tools\nxlink\pc\nxlinkpc.cs` (WinUSB; since 2026-12-09 probes GET_CONFIGURATION and cycles the hub port as recovery).

## The bug
Mid-session (e.g. 6 minutes into a good, idle link) the phone logs `bus event reset speed=2` (UFX reset notification) and
goes to "unconfigured", but the PC never reset anything: the PC still has the device configured, GET_DESCRIPTOR still
works, GET_CONFIGURATION stalls. Nothing re-enumerates. The phone's soft detach (IOCTL_GENERICUSBFN_DEACTIVATE/ACTIVATE)
has never brought it back. A port cycle from the PC fixes it. Earlier logs also show bursts of suspend/reset pairs a few
seconds apart while idle.

## Strong lead
Android's device tree for this exact controller (`C:\zte\woa-redmagic\dt\live.dts` ~line 25271, node `dwc3@a600000`) has
`snps,usb2-gadget-lpm-disable`, `snps,dis_u2_susphy_quirk`, `snps,has-lpm-erratum`, `snps,hird-threshold = [00]`,
`snps,is-utmi-l1-suspend`, `snps,dis-u1-entry-quirk`, `snps,dis-u2-entry-quirk`. I.e. Android turns OFF USB2 LPM (L1)
in gadget mode and does NOT let the USB2 PHY suspend (GUSB2PHYCFG.SUSPHY). Windows' ufxsynopsys probably enables both
(bcdUSB 0x0210 + LPM in the BOS descriptor), and a wrong L1/PHY-suspend exit can look like a bus reset to the core.

## Steps
1. (done-1) Reverse-engineer `ref\ufxsynopsys.sys` (+ `ufx01000.sys` as needed; symbols may be available via the public
   Microsoft symbol server names in the PE debug directory — you may NOT download anything without the owner's OK, so
   work from strings/imports/disassembly unless the owner agrees): how does it program DWC3 `DCFG` (LPM capable bit),
   `DCTL` (HIRD threshold, L1 accept/reject), `GUSB2PHYCFG` (SUSPHY, ENBLSLPM), `GCTL`, and the BOS/USB 2.0 extension
   descriptor (LPM bit)? Which of these are controlled by registry values (find the value names the driver reads:
   `WdfDriverOpenParametersRegistryKey`/`IoOpenDeviceRegistryKey` + string literals) or by ACPI `_DSM` functions (find
   the `_DSM` UUID(s) and function indexes it evaluates, compare with Microsoft's documented "USB device-side drivers
   ACPI _DSM" for Synopsys) or by the UFX/USBFN registry (e.g. a way to report bcdUSB 0x0200 / no LPM).
   Deliverable `ANALYSIS.md` with citations.
2. (done-2) Map Android's quirks (Linux `drivers/usb/dwc3/core.c`, `gadget.c` — use your knowledge of upstream code,
   cite function names) to concrete DWC3 register bits, and say for each whether Windows can be told the same through a
   registry value, an ACPI `_DSM`/`_DSD` change in the DSDT (give the exact ASL to add to QCOM0C8B), or not at all.
3. (done-3) Implement the least invasive fix(es), all default-off, ranked:
   (a) registry values only (a `.ps1` that sets them, plus rollback),
   (b) ASL snippet for the DSDT patch the UEFI boot app applies (do NOT edit `tools\usbhost` yourself — put the ASL and
       the exact place it goes in `ASL.md`),
   (c) only if (a)/(b) are impossible: a tiny KMDF filter or service that re-applies the needed DWC3 register bits
       after ufxsynopsys starts (source in `ui\usbreset\nxusbq\`, built with the WSL clang toolchain like
       `ui\keys\nxkeys\build.sh`), switch `Enable` default 0, registers limited to the DWC3 block at 0x0A600000 with
       every offset/bit cited.
   TEST.md: how Claude applies each option, what to read back, and how to roll back.
