# NX789J (RedMagic 10 Pro, SM8750 / Adreno 830) — Windows 11 ARM64 bare-metal port

Working dir: `C:\zte\woa-redmagic` (Windows) + WSL `~/woa` (build tree, ext4).
Started 2026-11-28. Phone NOT needed for anything in "Done so far".

## Hard rules
- NEVER write XBL / xbl_config / ABL / TZ / HYP / AOP / devcfg / modem / any ARB-bearing image. The ARB fuse is one-way.
- UEFI is chainloaded by stock ABL as an Android boot image (EL1), like a Linux kernel. GPT primary stays as is.
- Ask the user before EVERY write to the phone (EDL or root `dd`).
- Recovery = EDL (Vol-Up + Vol-Down + USB). LUN4 GPT restore (gpt_main4 + gpt_backup4, BOTH). Full LUN dumps from
  2026-10-06 in `E:\nx789j-cold\nx789j-backup-20261006\` (lun-sde.img = whole LUN4 incl. boot_a/recovery_a/uefi_a).

## Layout
```
refs/                       clones, one per subdir, read-only
  Project-WyUEFI/           SM8750 EDK2 (Mu-Silicium), Linux boots on piano; nubia NP05J port + WoA pilot
  oneplus-open-windows/     SM8550/A740 full Windows port (WDDM/GPU/ZAP/WiFi/touch template)
  UniXNU-Pagani_SM8750/     OnePlus 13T SM8750: A830 "Gen8" backend facts, GPU firmware list
  Banners-Turnip/           Mesa Turnip A8xx builds + patches (tu_gen8.patch, tu8_kgsl_26.patch)
dt/                         our DTBs decompiled: vb_00..09 (vendor_boot SoC DTBs), dtbo_00..36 (board overlays)
stockfw/                    uefi_a / xbl_config_a / abl_a / imagefv_a ... extracted from the 10-06 LUN dumps
  uefi_a_dxe/               all 94 stock DXE .efi/.depex from our uefi_a
  np05j-bytediff.txt        byte diff of our DXEs vs NP05J's
tools/                      gptx.py (GPT+partition extract), fvx.py (FV->DXE), dxediff.py
```

## Findings (2026-11-28, offline)

### 1. WyUEFI already has a nubia SM8750 port — NP05J (REDMAGIC Astra tablet, SM8750P)
- "Phase 1 Hybrid" UEFI (`uefi/platforms/np05jPkg`, Mu-Silicium + stock Pakala DXEs) **boots on the real NP05J**
  via nubia ABL. It already carries the WoA pilot: 9 ACPI tables (DSDT/FACP/APIC/GTDT/PPTT/IORT/MCFG/SPCR/DBG2,
  compiled), KernelErrataPatcher for Oryon (ACTLR/AMCNTEN/PSCI patches), TZ/Hyp memory carve-outs, RAM cap,
  BIOS-setup "Windows 11 ARM" preset, UFS `ACPI\QCOM24A5` (inbox `storufs.sys` matches it), USB `QCOM0E08/PNP0D10`
  (inbox xHCI). Windows itself was never booted (nobody has; still "goal").
- Same SoC family, same vendor, same firmware line: NP05J = `BOOT.MXF.2.5.1` PakalaLA9; ours = `BOOT.MXF.2.5.1-00040.1`
  PakalaLAA.
- **Our DXEs are code-identical to NP05J's** for ~45 SoC drivers (same size, only ~160 B build-path/stamp differ).
  Their binary patches (ButtonsDxe, PmicDxe, SPMIDxe, TzDxeLA, UFSDxe, UsbConfigDxe, UsbPwrCtrlDxe) hit **zero**
  differing bytes in ours → apply unchanged. Really different: `QcomChargerDxeLA` (patch must be re-derived or the
  DXE dropped), `DisplayDxe` (panel; we use SimpleFb anyway), `NubiaBoardDxe`, the USB host stack (Xhci/Usbfn/
  UsbDevice ~7-14 KB diffs, unpatched upstream anyway).
- So the job for Phase 1 is "clone np05jPkg → nx789jPkg and change board values", not a from-scratch SM8750 port.

### 2. Our hardware facts (from our own DTB; confirm live on the phone)
- vendor_boot holds 10 SoC DTBs; ours should be `vb_03` = "Sun v2" (`qcom,msm-id <0x26a 0x20000>` = SM8750 v2).
  NP05J is SunP (0x27f) — same die family, different bin.
- GIC 0x16000000 (ITS 0x16040000), PDC 0xb220000 ranges identical to NP05J, UFS `ufshc@1d84000`, USB `a600000`,
  apps-SMMU 0x15000000, GPU `kgsl-3d0@3d00000` **Adreno830v2 chipid 0x44050001**, GMU 0x3d37000, KGSL SMMU 0x3da0000,
  ZAP region `0x9b09a000/0x2000` (same address the Open's A740 ZAP used).
- dtbo has 37 Qualcomm reference board overlays (MTP/QRD/CDP...) — the actually-applied one + nubia panel/touch nodes
  come from the live merged FDT (`/sys/firmware/fdt`) → pull on the phone.
- boot_a = boot header v4, kernel only. recovery_a = header v4, **no kernel** (recovery ramdisk on boot_a's kernel).

### 3. OnePlus Open (SM8550/A740) port — what transfers
- Boot: Aloha/Mu DXE + ACPI overlays on top of OEM firmware; WinPE then full Win11 from a `win` partition on UFS (4K).
- GPU (done 2026-11-25): `topazgpu_v12.sys`/`topazgpu_opt2.sys` WDDM 1.3 KMD (donor MakrSas/topaz-woa) +
  Mesa Turnip WDDM backend (`drivers/gpu/turnip-wddm/tu_knl_wddm.cc`) + Zink + DXVK 3.1.1 + Mesa d3d10umd/freedreno
  `ogpu_d3d10.dll` for DWM. Key fix: load ZAP via SCM PIL (PAS 13: INIT_IMAGE → MEM_SETUP(0x9b09a000,0x2000) →
  AUTH_RESET) then `CP_SET_SECURE_MODE(0)`; BOs above 4 GiB; GPU VA free list.
- A830 mapping: the Open's GMU/HFI/PM4 + CP init are A740 (gen7). A830 is **gen8**: UniXNU-Pagani notes a new Gen8
  backend is required; firmware set is `gen80000_gmu.bin / gen80000_sqe.fw / gen80000_aqe.fw / gen80000_zap.mbn`
  (pull from our /vendor/firmware). Mesa Turnip A8xx is upstream-experimental (Banners-Turnip tracks it). Linux
  `drivers/gpu/drm/msm` a8xx support + Qualcomm KGSL (`msm_kgsl`, our vendor_dlkm, source in the ZTE tarball) are the
  register-level references. → Phase 3, not before BasicDisplay desktop works.
- Wi-Fi on the Open needed a PMIC GPIO sleep clock; ours is "peach" (qca_cld3_peach_v2 / WCN7861 class) like NP05J.

### 4. Boot route on the NX789J (our ABL has no `fastboot boot` — getvar-only)
Every test = a partition write (EDL, or `dd` as root from Android/KSU). Options, safest first:
- **A. recovery_a** = UEFI boot image (kernel = BootShim+FD+DTB). Enter with `adb reboot recovery`. Normal boot_a
  untouched → a failed UEFI just means "reboot and Android is back". Unknown: whether nubia's LinuxLoader honours a
  kernel inside recovery_a (Xiaomi's didn't, WyUEFI status.md). Costs stock recovery on slot a (backed up).
- **B. Combined BOOT** (what NP05J ships): boot_a = our EvoX GKI kernel + BootSelect + UEFI, volume keys pick
  Android/UEFI for 3 s. Proven on nubia ABL. If broken → Android won't boot → EDL-restore boot_a.
- C. inactive slot boot_b + slot switch — avoid (nubia slot fallback misbehaves, see slot-recovery memory).

## Phase 0 — build environment (DONE offline unless noted)
1. WSL deps installed: acpica-tools (iasl 20230628), nasm, uuid-dev, gcc-aarch64-linux-gnu, lld/llvm, dtc, mtools,
   dosfstools, gdisk; venv `~/woa-venv` (uefi_firmware, pefile).
2. `~/woa/Project-WyUEFI` (clone) + `./build.sh sources --group firmware` → 16 pinned checkouts OK (Mu-Silicium 8471e47).
3. Toolchain check PASSED 2026-11-28: unmodified NP05J hybrid build → `~/woa/Project-WyUEFI/artifacts/np05j/
   Mu-nubia_np05j-DEBUG.img` (3,076,096 B, same size as upstream's documented artifact) + FD + helper zip.
   Needs clang-19 (Ubuntu clang-18 lacks `-mtune=oryon-1`):
   `cd ~/woa/Project-WyUEFI && PATH=/usr/lib/llvm-19/bin:$PATH CLANG_BIN=/usr/lib/llvm-19/bin/ bash tools/build_np05j_hybrid.sh DEBUG`
   This image is for NP05J — do NOT flash it on the NX789J.
4. Windows side (later): EWDK ISO already at `E:\nx789j-cold\ewdk\EWDK_28000_260714.iso` (WDK/MSVC for ARM64 drivers);
   NO Windows 11 ARM64 media on the PC (E:\nx789j-cold\isos has x64 only; the ARM64 LTSC eval ISO was deleted
   2026-10-14; E:\nx789j-cold\droidvm-iso\ltsc.qcow2 is an installed ARM64 LTSC VM, usable as a WIM source in a
   pinch). Need: Win11 ARM64 ISO + ADK WinPE ARM64 add-on → download needs user OK.

## Phase 1 — nx789jPkg UEFI, boot to UEFI menu, prove UFS/USB

Step 1 (phone, read-only, ~5 min, no writes) — capture board truth:
```
adb shell getprop ro.product.device; adb shell cat /sys/devices/soc0/soc_id /sys/devices/soc0/revision /proc/device-tree/model
adb shell su -c 'cat /sys/firmware/fdt' > dt/live.dtb          # merged DT = source of truth for ACPI
adb shell su -c 'cat /proc/iomem' > dt/iomem.txt; adb shell cat /proc/meminfo | head -1
adb shell su -c 'cat /proc/cmdline; cat /proc/bootconfig' > dt/cmdline.txt   # panel name, fb, ramoops
adb shell su -c 'ls -l /vendor/firmware* /vendor/firmware_mnt/image | grep -i gen8'  ; pull gen80000_*
adb shell su -c 'dmesg' > dt/dmesg.txt                          # framebuffer/cont-splash address, panel
adb shell su -c 'for p in boot_a recovery_a uefi_a xbl_config_a; do sha256sum /dev/block/by-name/$p; done'
```
(confirms the 10-06 dumps still match the flashed firmware.)

**Step 1 RESULTS (DONE 2026-11-28, read-only, nothing written).** Files: `dt/live.dtb/.dts`, `live/*.txt`,
`live/gpufw/gen80000_*`, `live/parts/*.img` (restore copies of boot_a, recovery_a, vendor_boot_a, dtbo_a, init_boot_a, vbmeta_a).
- NX789J, soc_id 618 rev 2.0, EvoX BP4A.251205.006, slot _a, KSU root OK. MemTotal 11.4 GB (12 GB SKU), DDR top 0xB_0000_0000.
- uefi_a / xbl_config_a / abl_a sha256 == stockfw dumps → the extracted DXEs are what's flashed.
- Panel `BF237_RM692H5_6P8_DEV0_DSC_CMD` (RM692H5 OLED, DSC cmd mode, dual DSI): **1216 x 2688**, 60/90/120 Hz timings, 72x158 mm.
- `splash_region` = **0xFC800000 / 0x2B00000 — identical to NP05J's Display_Reserved**. Only the PCDs change: width 1216,
  height 2688, 32 bpp (stride assumed 1216; verify on the first boot — if the image is sheared, the stride is padded).
- MemoryMapLib: every one of our 48 static reserved-memory regions is SAME or inside a larger NP05J entry (Gunyah/AOP/PIL
  blocks). NP05J NOMAP ends exactly at our first RAM 0x81960000; DXE_Heap end 0xD4E23000 == our RAM end. ramoops 0xE4A00000 SAME.
  **Differs:** the high-DDR hyp gaps. Ours: RAM 0x8_8020_0000–0x8_AF8F_FFFF, gap 0x8_AF90_0000–0x8_AFFF_FFFF, RAM 0x8_B000_0000–
  0x8_B72B_FFFF, gap 0x8_B72C_0000–0x8_BFFF_FFFF (NP05J gap1 @0x8AF300000+0xD00000, gap2 @0x8B12C0000+0xED40000) → regenerate
  from our `memory` node.
- GPU fw in /vendor/firmware: gen80000_{sqe.fw 111476, gmu.bin 88896, aqe.fw 25044, zap.mbn 12088} (+ zap.mbn.back, which differs).
- **Route A looks viable:** recovery_a is header v4 with kernel 0 + a 56 MB ramdisk. ABL LinuxLoader has the stock CAF
  "Recovery partition has no kernel" path (borrows boot_a's kernel only if recovery has none) → an image WITH a kernel in
  recovery_a should be booted from recovery. Restore = write back `live/parts/recovery_a.img`.
- NP05J packaging: BootShim (IN_PLACE, FD_BASE 0xA8010000) + FD + DTB as the header-v4 kernel; 0xA8010000 is inside our RAM.

Step 2 (offline) — create `uefi/platforms/nx789jPkg` from np05jPkg:
- names/GUIDs/dsc/fdf/toml; Binaries = our `stockfw/uefi_a_dxe` + `build_pakala_patches.py` (assert original bytes at
  every patch offset before writing; skip QcomChargerDxeLA or re-derive its 2 patches with Ghidra).
- Display: SimpleFb with OUR panel size + framebuffer base/size (from dmesg/iomem; NP05J used 0xFC800000).
- MemoryMapLib: start from NP05J's table, re-check every carve-out against our live reserved-memory + iomem
  (RAM size and the high-DDR hyp gaps differ per RAM SKU).
- ramoops/RAM-console address from our DT; drop the Synaptics touch DXE (NP05J-only); keep buttons (vol/power).
- DTB appended = our live.dtb (sanitised /chosen like NP05J's manifest).
- Build DEBUG → `Mu-nubia_nx789j-DEBUG.img` (header v4, kernel = BootShim+FD+DTB).

**Step 2 RESULT (DONE 2026-11-28):** `tools/build_nx789j.sh` (WSL, clang-19) + `tools/nx789j_overlay.py` build in a disposable
`build/nx789j-workspace` (package keeps the internal name nubia_np05jPkg for now). Output copied to `out/`:
`Mu-nx789j-DEBUG.img` sha256 2d01a928…a8dd (3,072,000 B, header v4, kernel = BootShim + FD + our DTB; DTB at +0x210000 fills
the kernel exactly). Verified by re-extracting the FD: all 45 Qualcomm DXEs byte-identical to our uefi_a; 8 patched ones differ
only by patch bytes + PE checksum (charger relocated -0x104); Np05jTouchDxe absent; 1216x2688 PCDs; SMBIOS NX789J; high-DDR
gaps ours. Open-source EDK2/Mu modules are compiled from source (expected to differ from stock).

Step 3 (ASK FIRST) — write it to **recovery_a** (route A), `adb reboot recovery`. Watch the screen: success = TianoCore
splash / boot menu with DEBUG log. Fail = hold power, Android boots normally. If ABL refuses kernel-in-recovery →
route B (Combined BOOT built with NP05J's `np05j-boot-repack`, boot_a backup taken first).

Step 4 — prove the platform in UEFI Shell: `map -r` sees UFS LUNs + GPT; USB host/keyboard (OTG), buttons.

Step 5 — Linux proof (optional, cheap): mainline `sm8750` DTS + simplefb + UFS + USB → initramfs shell from the ESP
(WyUEFI already builds a 7.3 kernel for np05j; retarget its DTS to ours). Not on the Windows critical path.

## Phase 2 preview
Carve `win` (NTFS 4Kn) + ESP from userdata (user OK'd wiping userdata) — only LUN0 userdata shrinks, LUN4/LUN1 GPT
untouched. Boot WinPE ARM64 (BCD: testsigning, nointegritychecks, hypervisorlaunchtype off, sos, bootlog) from ESP
via the "Windows 11 ARM" preset, then install Win11 → desktop on BasicDisplay over the GOP framebuffer.

## Step 3 attempt 1 (2026-11-28) — FAILED, device recovered
Wrote Mu-nx789j-DEBUG.img to recovery_a, `adb reboot recovery` → ABL fastboot menu (no error text) and ABL flagged
boot_a UNBOOTABLE (GPT attr 0x77→0xf7, primary+backup). `adb reboot recovery` had also left BCB "boot-recovery" in misc, so
every boot re-entered the UEFI → re-flagged boot_a. Recovered over EDL: TWRP recovery_a (that partition holds TWRP) + `tools/gptslot.py` fix (clears bit 55
only), verified, reset → TWRP → "Reboot system now" (clears BCB) → Android OK. Kit: `edl/` (read_gpt4, write_gptfix4,
restore_recovery_and_gpt, verify_all, read_misc, setboot, power_reset).
Before retrying: work out why ABL rejected a kernel-carrying recovery image (offline, LinuxLoader.efi reverse-engineering:
recovery header checks, ramdisk requirement, AVB on recovery, "Recovery partition has no kernel" branch), and make the trigger
non-sticky (reboot reason only, no BCB) so a failure costs one boot, not a loop.

## ABL analysis after attempt 1 (offline, 2026-11-28) — root cause found
Disassembled `stockfw/abl_dxe/LinuxLoader.efi` (llvm-objdump; `tools/xref.py` resolves adrp+add string refs → `re/ll.dis.ann`).
- Recovery decision (fn 0x2f678): loads recovery header; only if `header_version>=3 && kernel_size==0` → "Recovery partition has
  no kernel" → borrow boot_a. With a kernel present it boots recovery's own kernel → **route A is valid**.
- LoadImageAndAuthVB2 (fn 0x30d9c): reads os_version/SPL from the AVB footer props (com.android.build.boot.os_version /
  security_patch), else from the header; **header os_version == 0 → "Boot image header OS version == 0" → error exit**.
  Our WyUEFI image had os_version 0 (NP05J never flashes it raw: np05j-boot-repack copies the stock header page).
- Shared VB2 error exit (0x310a4): on A/B devices calls **HandleActiveSlotUnbootable()** → that's what flagged boot_a, then fastboot.
  ⇒ ANY image ABL rejects costs a boot_a flag + EDL GPT fix. Get the image right offline.
- vbmeta_a flags = 3 (verification disabled), so AVB hashes are not the issue; footers are still read for the props.
- BootShim (InPlace.S) only checks it runs at FD_BASE 0xA8010000 (= where ABL loads kernels here; Linux _stext 0xA8010000),
  else `wfe` hang (a hang does NOT flag the slot). It does not use the Image header image_size.

**Fix (tools/pack_recovery_uefi.py, now the last step of build_nx789j.sh)** → `out/recovery_a-uefi-nx789j-DEBUG.img` (100 MiB,
sha256 facd024f…8ed0): header os_version := TWRP's (0xc75d263c), signature_size := 0, Image image_size := full payload
(0x2eb0b2, so ABL doesn't place data over the appended DTB), AVB hash footer like TWRP's (Algorithm NONE, 'recovery',
props os_version 99.87.36 / security_patch 2099-12-31).
**Non-sticky trigger:** `tools/rebootreason/rebootreason recovery` (static aarch64, raw reboot(RESTART2,"recovery") syscall after
sync) — no init, so no BCB in misc. Outcomes: UEFI shows = success; hang = hold power → Android (misc clean); ABL reject =
fastboot + boot_a flagged → `edl/` GPT fix + TWRP restore (no loop).

## Attempt 2 (2026-11-28) — FAILED again, recovered (EDL GPT fix + TWRP restore; misc stayed clean = trigger OK)
Fixed image (os_version/footer/sig/image_size) still → fastboot + boot_a flagged. Further RE: header validator (0x90b0) passes
our v4 values; no other obvious reject. **Logs:** UEFI writes per-boot logs (incl. ABL) to the `logfs` FAT partition
(UefiLog*.txt / ULg*.txt) — but only at ExitBootServices, so ABL-failed boots leave no log. A good TWRP boot log shows
ABL loads boot, recovery, pvmfw, vbmeta_system, dtbo, init_boot, vendor_boot; boot state green.
**Next experiment (control):** `exp/ctl/ctl.img` (sha 1de29878…) = boot_a's EvoX kernel + TWRP ramdisk, TWRP header values +
TWRP-like footer = a normal kernel-carrying recovery. Boots TWRP ⇒ kernel-in-recovery works, logfs gets the path log, bisect the
UEFI payload (ramdisk 0? Image header?). Fails ⇒ nubia ABL doesn't do kernel-in-recovery ⇒ route B (Combined BOOT on boot_a).

## Control experiment (2026-11-28) — ROUTE A IS DEAD on NX789J
exp/ctl/ctl.img (EvoX kernel + TWRP ramdisk, TWRP header values + footer; a textbook kernel-carrying recovery) → fastboot
in ~6 s + boot_a flagged, exactly like the UEFI images. ⇒ nubia ABL rejects ANY recovery image with its own kernel; the UEFI
image was never the problem. Recovered via edl/ (GPT fix + TWRP), Android OK, misc clean.
**Next: route B** = NP05J-proven Combined BOOT on boot_a (stock header page + BootSelect + RelocShim + Android kernel + UEFI,
via np05j-boot-repack). Needs: BootSelect/EarlySplash ported to 1216x2688 portrait + our keys; boot_a backup (live/parts);
failure recovery = EDL write boot_a backup + GPT fix (add to edl/ kit before the first attempt).

## Route B prepared (2026-11-28, offline) — Combined BOOT on boot_a (piano-verified design)
WyUEFI docs/status.md confirms our wall on piano (SM8750): "Standalone Recovery ... ABL does not load vendor_boot or pvmfw on
the Recovery-with-built-in-kernel branch, stalling boot in Fastboot; Combined BOOT takes the normal boot path". Combined BOOT
(Android passthrough + UEFI) is **verified on device on piano**; NP05J's own BootSelect variant is untested (and its UEFI path
copies over its own running code) → we use the **piano** selector + repacker.
- Selector `routeb/selector/` (from uefi/handoff/bootselect): ported framebuffer 3200x2136 → **1216x2688 portrait** layout,
  subtitle. SPMI DT check + key PPIDs (PON 0x013 = PMK8550 SID0, vol-up 0x18D = PM8550 SID1 GPIO6) are IDENTICAL on NX789J,
  splash region identical. Picker: 3 s, Vol-Up Android / Vol-Down UEFI / Power confirm, default = Android, held keys ignored,
  any DTB/layout doubt → untouched Android kernel. Build: `make OUT=out` (clang-19), pad to 16 → bootselect-padded.bin
  (25152 B, memory 33344, metadata 24000).
- UEFI: `NX789J_LAYOUT=combined tools/build_nx789j.sh DEBUG` → FD_BASE 0xA7100000 / 3 MiB (upstream SM8750 dodge layout),
  piano BootShim (copies FD, EMBED record) → out/combined/{fd.bin,shim.bin}.
- Repacker: host build of android/native/piano-boot-repack.c (~/woa/routeb/boot-repack-host); app.bin = minimal APPv1 stub.
- **out/boot_a-combined.img** sha 10ac81e9…023c (96 MiB). Verified offline: restore → byte-equal original boot_a (4c2a9c92…);
  header page differs only in kernel_size; GKI differs only in 5 bytes (code1 branch + image_size); AVB NONE footer 'boot'.
- Failure recovery: edl/restore_boot_and_gpt.xml (orig_boot_a.img @ LUN4 113318 x24576 + GPT fix) + verify_boot_gpt.xml.
- Flash (needs user OK): root dd to boot_a + full readback hash; normal reboot (no recovery/BCB). Expect picker ~3 s.
**2026-11-28 FLASHED route B:** boot_a = boot_a-combined.img (readback 10ac81e9 ✓). Normal reboot → **Android booted through
Combined BOOT** (boot_completed=1, slot _a, kernel 6.6.92 KSU, boot_a still 10ac81e9). Android passthrough WORKS on NX789J.
Next: UEFI path (reboot, Vol-Down at picker, Power).

## MILESTONE 2026-11-28 ~13:40 — nx789j UEFI BOOTS on real hardware (route B, picker → Vol-Down → Power)
- Picker renders correctly (portrait port OK, BGRA32 fb at 0xFC800000 stride 1216 confirmed).
- UEFI reaches BDS → Np05jBootMenuApp menu (Android / Windows 11 ARM / Linux DT / Linux ACPI / BIOS Setup / UiApp /
  Shell / Boot file). Menu layout is NP05J landscape (right side clipped) and branding says NP05J → cosmetic TODO.
- USB device mode WORKS: composite VID 1209 PID 8750 "SUNUEFI-NP05J" = SunUEFI Fastboot + USB serial (COM3 = UEFI log ring;
  saved live/uefi-com3.log). fastboot getvar: product np05j-sunuefi, storage-policy sunuefi-partition-writes (never flash with it).
- RAM: all 12 GB mapped incl. high DDR with our gaps. **UFS works**: FAT mounted on 6 partitions (status line "7 VOLS").
  Charger/PMIC/ADC OK (UsbinValid=1, 4268 mV).
- Expected noise (also in stock logs): SPSS PIL, TZ diag/featenabler TA, mbox 14, SCMI perf level.
- **BLOCKER for Windows: `AcpiPlatform.efi` start failed: 00000001 (LOAD_ERROR) → no ACPI tables installed.** Next offline task.

## Follow-ups (2026-11-28, offline)
- **ACPI is NOT broken:** "AcpiPlatform.efi start failed: 00000001" = EFI_REQUEST_UNLOAD_IMAGE (DXE_ERROR(1)), AcpiPlatformDxe's
  normal exit after installing all tables (its failures return EFI_ABORTED=21). FD carries FFS 7E374E25 (PcdAcpiTableStorageFile)
  with 9 prebuilt NP05J tables (Silicium-ACPI/Platforms/ZTE/nubia_np05j + Pakala FACP/APIC/GTDT/PPTT). DSDT: CPU0-7, UFS0
  QCOM24A5, GIO0, UARD, URS0/USB0 QCOM0E08, PCI0+WCN0, SPI4+TPL0 SYNA3930 (NP05J touch, TSEN=0 in WoA preset), PWRB, BTNS.
  TODO (Windows phase): NX789J DSDT review vs our DT (touch, buttons, PCIe/WCN, battery), disable TPL0.
- **Boot menu portrait layout** added to the overlay (step 5): column 48..W-48, 2x2 util grid, banner+hints below, branding
  "REDMAGIC NX789J", "12GB". Other screens (BIOS setup, file browser, reset dialog) are still landscape-fixed → later.
- `tools/build_routeb.sh` = one-shot route B build (UEFI combined + selector + repack + restore round-trip check).
  Current: out/boot_a-combined.img sha 5da4e198…5163 (not flashed yet; on device = 10ac81e9).
- 2026-11-28: idling in the UEFI menu >5 min → "watchdog timer reset" → back to Android (EDK2 BDS arms a 5-min watchdog for
  every launched boot option). Fixed in overlay step 6: menu calls gBS->SetWatchdogTimer(0,...).
- **FLASHED boot_a = 0d1b56ea…f94f** (portrait menu + watchdog fix), readback OK; Android passthrough re-verified (25 s, slot _a).
- 2026-11-28 ~13:55 OPEN BUG: in the UEFI menu, keys do nothing (Vol/Power), screen stays drawn, firmware still alive
  (UEFI fastboot answered getvar). Earlier idle >5 min showed "watchdog timer reset" then froze (ResetSystem hang?).
  `fastboot reboot` test was inconclusive (device had already left USB; phone came back on Android). Next: (1) check whether
  ButtonsDxe input works at all (log key events / BootMenu input source), (2) test ResetSystem via UEFI fastboot `reboot`
  while the menu is up, (3) check reset-notify handlers / PSCI SYSTEM_RESET. Portrait menu layout confirmed OK on device.
- 2026-11-28 ~16:00 menu 'freeze' = ResetSystem cold HANGS (user: only after selecting ANDROID; keys/menu fine for 12+ min, serial probe 36/36). Flashed instrumented boot_a b4e92c8b (reset-notify/PSCI logging + SYSTEM_RESET2 fallback). Stuck-state log: fastboot oem ramlog + get_staged.
- 2026-11-28 ~16:10 ROOT CAUSE: boot-time ResetSystem notify chain: RpmhDxe+0x1554 ok, ClockDxe+0x1cfc ok, UFSDxe+0x3f1c NEVER RETURNS (log live/ramlog-reset.txt). Fix: overlay §7 skips boot-time reset notifies (runtime already skips them). Built boot_a c62b9638 (not flashed yet).
- 2026-11-28 ~16:20 FIXED (verified on device): boot_a c62b9638 — menu ANDROID -> reset -> picker -> Android. Reset-notify skip works.
- 2026-11-28 ~16:30 Windows phase PREPARED (nothing run on phone): carve/ (new LUN0 GPT userdata 117G + esp 512M + win 100G, EDL XMLs incl. carve_and_write_win.xml, undo, RUNBOOK.md), tools/carve_lun0.py, tools/win/{build_win_vhdx.ps1, unattend.xml, parts_from_vhdx.sh, push_parts.sh}. Overlay §8: Win11 preset keeps ACPI touch off. Waiting on: ISO choice/download OK, user's backup done, wipe OK.
- 2026-11-28 ~16:45 Windows image READY: Win11 ARM64 26H2 26300.9457 Pro (ISO sha 8992F2D2..23E9C verified), C:\woa-win\nx789j-win.vhdx (4Kn) -> carve\esp.simg (30 MB) + carve\win.simg (16.4 GB), simg round-trip == esp.img 0a4d2337 / win.img 24cc2eee. qemu-img can't read 4K-logical VHDX -> tools\win\vhdx2raw.py. Next: user finishes backup -> EDL carve_and_write_win.xml (RUNBOOK.md).
- 2026-11-28 ~17:47 CARVE DONE: LUN0 new GPT (both verified), metadata+userdata erased (Android then formatted both: metadata f2fs found), esp verified byte-exact, win written (head 1GiB + last sector hashes match). fh_loader lessons: img2simg FILL chunks break fh_loader ('sparse_read' error, session wedged -> needs fresh EDL); >~10k chunks overflow XMLStringTable; use tools/win/coarse_simg.py (RAW+DONT_CARE, <=64MiB chunks) and ERASE target first (DONT_CARE keeps old data; UFS erase reads back 0). Android bootloop seen once after wipe (slot a stays succ=1, misc empty) - cause TBD.
- 2026-11-28 ~17:55 MILESTONE: picker -> UEFI auto-launched Windows Boot Manager from the new ESP; Windows logo on screen, 'App Log Flush' = ExitBootServices reached (winload handed off to the kernel). Outcome pending (photo from user). Android still bootloops early (no USB enumeration) - ramoops dump tooling ready: tools/ramoops_get.ps1 + ramoops_dump.py.
- 2026-11-28 ~18:00 Windows hung on logo (no spinner). Picker 'UEFI' auto-launched Windows (EMBED target WINDOWS) -> overlay §10 stays in menu; §9 maps RamConsole 0xE4A00000 (dmem there faulted -> UEFI ASSERT). Staged: carve/w_boot_esp.xml = boot_a b5e43a80 + ESP with BCD bootux disabled/quietboot no (esp.img 30bfc3a4). Original ESP image ~/woa/winparts/esp.orig.img.
- 2026-11-28 ~18:25 ANDROID BOOTLOOP ROOT CAUSE (ramoops via UEFI shell dmem, tools/ramoops_dump.py; dmem rows have a '-' mid-row!): vold 'Key not found in /metadata/vold/metadata_encryption/key' + 'read_key failed in mountFstab' -> /data not mounted -> tethering APEX not active -> init 'reboot ... netbpfload-missing' at ~7 s. Userdata encrypted with a key metadata no longer has (forced resets mid first-boot). Fix: carve/wipe_data_again.xml then ONE clean boot.
- 2026-11-28 ~18:40 FIRST post-wipe boot log (live/ramoops-boot1.txt): no key error; 'vold: keystore2 ... earlyBootEnded failed', then reboot 'netbpfload-missing' at 6.97 s (tethering APEX not active -> /data not set up). init lines ratelimited -> built boot_a 73daae9c with Android cmdline printk.devkmsg=on (edl/orig_boot_a-devkmsg.img, AVB footer re-added, same salt). Staged carve/devkmsg_and_wipe.xml.
- 2026-11-28 ~18:45 ANDROID BOOTS on the carved layout: clean wipe (metadata + userdata head) + boot_a 73daae9c (Android cmdline printk.devkmsg=on) -> first boot OK. Earlier first boot (18:29, same wipe, cmdline empty) died with netbpfload-missing; cause not pinned (first-boot race? forced resets?). If it recurs: same wipe + capture via UEFI shell (tools/ramoops_get.ps1). Windows: ESP has verbose boot (bootux disabled), test via UEFI menu tile next.
- 2026-11-28 ~19:00 Windows NOT running: whole win partition byte-identical after 2 boot attempts (64MiB chunk hashes, phone vs win.img) -> kernel never reached storage. ESP dir timestamps changed (bootmgr ran). logfs not updated by our UEFI. Hypothesis: direct-framebuffer writes invisible on cmd-mode panel (winload sos text never showed) -> BSOD would be invisible too. Test: tools/fbpoke.py via shell 'mm' interactive. Root back on Android (KSU-Next 3.4.2 manager reinstalled, shell granted) -> ESP edits via adb dd now.
- 2026-11-28 ~19:50 AUTONOMY: boot_a request=uefi (repack 'request --target uefi', persistent) -> picker auto-boots UEFI (19 s); UEFI fastboot allowlist +esp/+win (overlay §12, boot_a 2f4e1d88 / requefi 87ae4195). Gunyah virt watchdog SMCs (from gh_virt_wdt.ko): SET_TIME 0x86000008(bark,bite ms; 0xffff=keep), CONTROL 0x86000005 (3 on/2 off), PING ...07, STATUS ...06. FbTest armed it (40/50 s) + EBS -> bite fired -> phone landed in ZTE crash-dump mode QUSB_BULK 19D2:0112 (no COM driver, re-enumerates every ~10 s) => must clear the dload cookie (SCM 0xC2000502 TCSR 0x01FD9000 = 0) before arming. FbTest colour result: ask user.
- 2026-11-28 23:10 FbTest v1 showed NO bands at all (not even pre-EBS red, despite a 3 s stall) -> direct FB writes are NOT scanned out by themselves (cmd-mode panel; fbpoke's line likely appeared only because shell console Blt flushed). FbTest v2 (red direct, then yellow 16x16 Blt, serial log): TCSR dload 0x1FD9000 read 0x10 (FULLDUMP) -> wrote 0 -> read 0, wdt SMCs all 0; bite STILL -> QUSB_BULK dump mode. Next suspect: IMEM dload magic 0x14680000/+0x1c dload_type, IMEM cookie 0x146AA000 (both mapped by our MemoryMapLib).
- 2026-11-28 23:30 USER: FbTest v2 red appeared BEFORE yellow Blt, then green + blinking blue/white post-EBS => direct FB writes ARE scanned out (video-mode-like refresh), CPU alive post-EBS, display is NOT the Windows blocker (v1 'no bands' was probably missed). IMEM 0x14680000: +0 ptr 0x4C1F8DB40, +0x10 dump table 0, +0x1c dload_type FFFFFFFF -> no classic magic. dmem 0x146AA000 = SYNC EXTERNAL ABORT (secure) -> UEFI ASSERT; but USB fastboot still alive and 'fastboot reboot' recovered it (back in UEFI in 27 s). Gunyah wdt bite -> dump mode even with TCSR dload=0. Options: WinUSB/usbipd for 19D2:0112 + Sahara RESET from host, or user force-restart per hang.
- 2026-11-28 23:50 AUTONOMOUS HANG RECOVERY WORKS: usbipd-win 5.3.0 installed (MSI in dl/usbipd), 'usbipd bind --force --hardware-id 19d2:0112' (only the dump-mode ID; UsbDk present so --force needed). tools/sahara_reset.py (WSL root, pyusb): HELLO v2 mode 2 -> HELLO_RESP -> MEMORY_DEBUG_64 -> RESET 0x07 -> RESET_RESP 0x08 -> phone reboots -> UEFI (request=uefi) in 22 s. tools/dump_reset.ps1 = wait+attach+reset+wait-UEFI. Loop: arm Gunyah wdt + launch Windows -> hang -> bite -> dump -> dump_reset.ps1 -> UEFI.
- 2026-11-29 00:00 ROOT CAUSE of the post-EBS hang: KEP NEVER RAN. Boot menu is the BootManagerMenu load option -> EfiBootManagerBoot does NOT signal ReadyToBoot for it, and Np05jLaunchEfiPathOnVolume uses plain LoadImage/StartImage -> KEP (BdsDxe NULL-lib, hooks gBS at ReadyToBoot) never hooked (KepProbe: AllocatePages/EBS in DxeCore). WdtArm.efi now calls EfiSignalEventReadyToBoot -> serial: '[KEP] Winload .text 0xA6817000-0xA6ABCE00', '[NP05J_KEP] Patched 1 ACTLR_EL1 in winload' -> DDR dump after 30 s bite shows lsass/winlogon/samsrv/kerberos/userenv loaded = WINDOWS REACHES USER MODE. Sahara dump tooling: sahara_dump.py (drain ZLP after 512-multiple reads, ~33 MB/s), win_cycle.ps1, ddr_scan.py. Don't read OCIMEM past 0x146AA000 (secure).
- 2026-11-29 ~00:40 free run (KEP on, no wdt) 25+ min: no USB device at all, no reboot. Unknown screen state -> asked user. New boot_a built w/ overlay 14 (launcher signals ReadyToBoot): out/boot_a-combined.img fbb63b2b, requefi 13a03040 (old requefi 87ae saved as .bak). Not flashed yet.
- 2026-11-29 ~01:10 USER SCREEN REPORT after KEP free run: spinning logo + 'The computer restarted unexpectedly or encountered an unexpected error' = Windows Setup specialize/OOBE was interrupted by our earlier watchdog-bitten runs (try5/6) -> setup state poisoned. WINDOWS RUNS + DISPLAYS. Fix: fresh carve\win.simg via UEFI fastboot (allowlist has win) + tools/win_babysit.ps1 (relaunches bootmgfw with KEP on every reboot back to UEFI, no watchdog).
- 2026-11-29 09:47 fresh win flashed (52 min: raw 15.3G @~7.7MB/s + 937s zero-fill of 86577 MiB, UEFI write+readback; next time erase + coarse image). Launch #1 with KEP: user sees 'Starting services' -> 'Getting ready'.
- 2026-11-29 10:02 launch#1 ran 09:47->09:49 then rebooted (setup reboot), launch#2 09:49:44 still up; user saw blank screen after leaving it (probably Windows idle display-off; not confirmed). No USB.
- 2026-11-29 ~10:15 MILESTONE: WINDOWS 11 ARM64 DESKTOP on NX789J (user confirmed) after forced restart + relaunch with KEP via win_babysit.ps1. Blank screen before it = likely idle display-off. Open: no input/USB drivers, display timeout, boot_a 13a03040 (launcher signals ReadyToBoot) not yet flashed.
- 2026-11-29 USB work: tools/usbhost/UsbHost.efi (ESP \EFI\nx) = drop usbfn -> 25s cable swap -> gUsbControllerInitGuid starts host (UsbConfigDxe) -> XhciDxe connect -> list devices + key echo -> patch DSDT URSE=0 (USB0 PNP0D10) -> ReadyToBoot -> bootmgfw. Log \EFI\nx\usbhost.log. Deploy: tools/esp_add.ps1 (fastboot fetch esp, mcopy, flash back).
- 2026-11-29 10:20 UsbHost run 1 (user): no keys, adapter gets NO POWER (phone not sourcing VBUS). Next: read usbhost.log; try powered hub / enable VBUS.
- 2026-11-29 ~10:30 run 2: forced host works (role1, PP set, portsc 2A0 = RxDetect, no CCS) but role reverted to 2 before boot (UsbConfig Type-C watcher sees powered hub as source). Run 3 build: no start event, force host + run xHC, 60s watch w/ re-force, EBS hook keeps role. Deployed 10:36.
- 2026-11-29 ~10:50 USB runs 3/4: HS PHY regs identical before/after disconnect + M31 reinit -> PHY not the problem; forced host stays portsc 2A0 no CCS with PD charger hub. Conclusion: PD hub = source = data DFP, needs PD DR_Swap (no PD stack in UEFI); unpowered OTG needs phone VBUS (PMIH010x, owned by ADSP/pmic_glink; do NOT poke charger regs blindly). Data path in host mode still UNVERIFIED (never had a pure powered device). Next: power-injecting OTG Y-cable or self-powered USB-A hub + plain C-A adapter; else firmware VBUS research.
- 2026-11-29 11:04 run 5 deployed: UsbPwrCtrl protocol {e07df17e-e79e-4150-9378-50623a14994a} rev 0x10003 (from UsbPwrCtrlDxe disasm, re/usbpwr.s): fns [Init,GetVbusDetect,GetVbusSourceOK,GetPortType,GetUsbId,GetTypeC,GetPd,SetSnkMax,SetSrcMax,SetVbusEn,SetVconnEn](port,...). App enables VBUS only when vbusdet==0 (PC out). Test with NO charger.
- 2026-11-29 11:12 run 5 + info dump: SetVbusEn -> Success but sourceok=0. Port0 cfg type 2 = PmicSchg+0x60(pmic 7) and that function is a STUB (mov x0,0; ret) in our PmicDxe (base D2FBB000, re/pmic.s 0x20010). => UEFI cannot source VBUS; OTG boost belongs to ADSP (pmic_glink). Not poking charger regs. Remaining: externally powered OTG path (passive C OTG Y-cable with power input, or self-powered USB-A hub + C->A adapter), or ADSP bring-up (large), or touch driver.
- 2026-11-29 ~11:24 MILESTONE: USB WORKS IN WINDOWS (user): keyboard, mouse, USB sticks. Setup: UsbHost.efi (forced DWC3 host, no UEFI enumeration needed, DSDT URSE=0 -> USB0 PNP0D10, EBS hook keeps role) + user's 3-port hub with micro-USB external power, USB-C end into phone (non-PD). UEFI side showed no connect; Windows usbxhci works. TODO: run it from boot menu w/o PC (boot_a), quick mode without 60s waits; display/sleep timeout off; phone likely not charging in Windows.
- 2026-11-29 11:50 boot_a WRITTEN from UEFI with tools/bootw/BootWrite.efi (CRC-checked, readback VERIFY OK): requefi 74921319 (crc d8e35a09). Previous 87ae4195 = out/boot_a-combined-requefi-87ae.img.bak. Includes overlay 14 (ReadyToBoot) + 15 (Windows tile -> \EFI\nx\UsbHost.efi, quick mode). UsbHost.efi also has edl mode (TCSR cookie ignored by XBL -> reboots to UEFI). \EFI\nx\boot_a.img left on ESP (delete later).
- 2026-11-29 ~11:55 VERIFIED (user): Windows 11 tile boots from phone menu with USB keyboard/mouse, no PC. Next candidates: charging/battery in Windows, network (USB Ethernet), touch, GPU (A830).
- 2026-11-29 SSH into Windows works (ssh nx@PHONE_IP over Tailscale). Kernel-Processor-Power 55: perf state None, idle None, nominal 1997 MHz -> CPU clock fix needs firmware (SCMI/CPUCP) or ACPI _CPC.
- 2026-11-29 12:20 CpuFreq.efi (tools/cpufreq): SCMI perf over shmem 0x17B4E000 / doorbell 0x17830104 works. domain0 = cpu0-5 (384..3532.8 MHz, 16 levels by INDEX), domain1 = cpu6-7 (1017.6..4473.6). Boot defaults idx8 (1996.8) / idx3 (1689.6) = what Windows showed. First test: set 0 10 (2400) + set 1 7 (2649.6), then boot via UsbHost.
- 2026-11-29 12:25 Windows verify: cpu0-5 = 2400 MHz (idle+load, 60 s all-core ok, no crashes); cpu6-7 counter still 1690 but single-thread core6 1.18x faster than core0 -> set likely applied (counter stale). WU events = Store apps only. Not yet in tile.
- 2026-11-29 12:30 set 0 11 / 1 9: cpu0-5 = 2746 MHz verified (dependent-chain timing 876 ms = 2.74 GHz), 90 s all-core load OK, 0 WHEA/Kernel-Power events. cpu6-7 = 1.69 GHz (1424 ms) -> domain1 set has NO effect (LEVEL_GET -2: prime cluster likely powered off while UEFI runs, resets to default at Windows core bring-up). Earlier 'core6 18% faster' claim was wrong (PowerShell loop unreliable). tools/win/clkmeas.ps1 measures.
- 2026-11-29 12:36 tile UsbHost.efi sets cpu0-5 to SCMI idx 11 (2.75 GHz) before bootmgfw (arg 'stock' skips; 'clk' = clocks only). Verified via CpuFreq query: level get 11 (immediate get after set still shows old 8 - async). Phone handed to Android for charging.

## Next plan (proposed 2026-11-29, after desktop + USB + SSH + 2.75 GHz)
0. Safety net: keep one good ESP snapshot + BCD copy, prune live/esp_upd/esp_before_*.img (6 GB). Restore paths: boot_a images in out/, win = carve\win.simg (~1 h) + redo nxssh.ps1.
1. Driver toolchain: EWDK (E:\nx789j-cold\ewdk -- E: not connected 2026-11-29), testsigning on (BCD backup first), hello-world KMDF installed over SSH.
2. First own driver: prime-core clocks (SCMI domain 1, shmem 0x17B4E000) + temperature readout; then fan control.
3. Wi-Fi (WCN peach, PCIe disabled in ACPI now) -- no tether phone. Research ARM64 driver match first.
4. Touch: goodix_thp over SPI = raw-data host processing -> hard; check for a firmware coordinate mode first.
5. Battery/charging: needs ADSP (pmic_glink) bring-up -- hard.
6. GPU Adreno 830 (gen8) -- largest; Turnip WDDM.
Quick win: RDP over Tailscale (needs a password on user nx) -- use the desktop from the PC.
- 2026-11-29 ~13:30 overlay 16 (tools/patches/autoboot.c): menu counts down 5 s then launches Windows; any button cancels; one-shot \EFI\nx\stay keeps menu. boot_a 29f1e55a (requefi) flashed from Android: adb shell su -mm -c dd of=/dev/block/sde12 (plain su = permission denied), readback OK. Previous 74921319 = out/boot_a-combined-requefi-7492.img.bak. Reboot test: UEFI +31 s, gone +38 s (Windows).
- 2026-11-29 ~13:50 FLASHING OVER SSH from Windows works (no cable): tools/win/boota.ps1 (disk 4 part 12 via CreateFile; read + same-image write VERIFY OK 29f1e55a). ESP: mountvol S: /s. UEFI-once: New-Item S:\EFI\nx\stay. Recovery from a bad boot_a still needs cable + EDL. Wi-Fi: no public Windows driver for DEV_17CB_110E (peach, ID unconfirmed); C:\ewdk is a junction to E:\ (not connected; PC lacks ports). testsigning already Yes.
- 2026-11-29 ~14:10 OWN WINDOWS DRIVERS WORK. Kit: NuGet WDK.ARM64 10.0.26100.6584 + SDK.CPP(.arm64) 10.0.26100.9457 in sdk/pkg; drivers/build.sh <name> (WSL clang-19 + lld-link; needs drivers/loadcfg.c load-config table + .reloc or loader error 487); drivers/sign.ps1 (existing 'CN=NX789J WinGPU Test' cert; phone testsigning Yes); drivers/deploy.sh <name> "K=V;..." (demand-start service over SSH). nxclk.sys sets CPUCP SCMI levels from Windows: prime cores Level=9 -> 3.07 GHz (timing verified), stable under 90 s all-core load, 0 WHEA events (Windows counter still says 1690). Not yet auto-start at boot.
- 2026-11-29 ~14:20 nxclk auto-start (sc config start= auto, Domain=1 Level=9) VERIFIED after reboot: driver RUNNING, prime 3.07 GHz, main 2.74 GHz, no crash events; SSH back ~3 min after shutdown. Undo: sc.exe config nxclk start= demand (or delete).
- 2026-11-29 Wi-Fi verdict: chip = peach, PCI 17CB:110E (in stock cnss2.ko aliases; not read from device). No public Windows driver for 110E found (catalog none; X2 laptops use FC7800/QCC2072). Also needs PCIe0+WLAN power bring-up. Parked. Reboot->network took 99 s (adapter Remote NDIS; identifying at +17/+63 s) -- user: tether phone thinks still connected.
- 2026-11-29 ~13:20 nxtemp.sys (drivers/nxtemp): TSENS readout works (MaxC10 459 = 45.9 C; Zone0..3), registry under Services\nxtemp (deploy.sh nxtemp "" keep; demand-start, not persistent). Fan: GPIO210 enable alone -> tach 0; needs PMIC PWM (pm8550@1 GPIO9 func1 / PWM 0xeb00) -> set from UEFI (vendor SPMI) and log to ESP, readable from Windows. ChatGPT (Codex app) got wifi/BRIEF.md; watcher on wifi/done (task bnsrh3gda).
- 2026-11-29 13:24 fan: UsbHost fanprobe (one-shot) set PMIC SID1 GPIO9 (TYPE 0x10/0x13, was input) to output high; verified readback. nxtemp FanEnable=1 (GPIO210) still tach 0 -> asked user if fan audible. FanProbe only runs when \EFI\nx\fanprobe exists. ESP update from Windows works (UsbHost.bak kept). ChatGPT Wi-Fi result (wifi/done): blocked, same conclusion; FINDINGS.md has PCIe/WLAN power plan (WLAN_EN GPIO16, PERST 102, CLKREQ 103, WAKE 104).
- 2026-11-29 14:10 USB dead after reboot: Windows USBXHCI "PrepareHardware for xHCI failed" + LiveKernel 0x144/0x1029; UsbHost.log showed usbfn handles 0, xhc usbcmd=0 usbsts=0x801 (CNR) - working runs always 1/0. Cause (inferred): without usbfn started nothing powers/clocks DWC3. UsbHost now (v10 = previous source): signals usb start event {1C0CFFCE} when no usbfn, enables gdsc/clocks via Clock protocol, retries on CNR. Deployed from Android (sha 9f51522860e4b458, previous = UsbHost.bak 34ddeef4), fanprobe re-armed. UNVERIFIED on hardware. Android can read Windows logs: mount.ntfs -o ro /dev/block/sda14; ESP = sda13 (vfat).
- 2026-11-29 fan: stock soc_fan.ko disasm: PWM pin (PMIC SID1 GPIO9) is ACTIVE LOW for speed (level 5 = held low, levels 1-4 inverted PWM 5500ns*level/40000ns); we had held it high. FanProbe now writes low; spin test pending.
- 2026-11-29 14:14 USB FIX VERIFIED: log shows usb start event -> usbfn 1, usbsts=0x10 (ready), portsc1 connected=1, Windows+SSH up.
- 2026-11-29 14:16 FAN SPINS. Root cause: GPIO210/183 are egpio pins; CFG bit 12 (egpio_enable) must be set to claim them for APSS (bit 11 = egpio present). With it: EnIo=3, tach ~900 Hz. nxtemp now: FanEnable 0/1/2(auto, default), FanOnC10=650, FanOffC10=550, FanOn out; auto on/off verified by moving thresholds. Full speed only (PMIC GPIO9 held low by UsbHost every boot, no flag; ESP sha d02cf5c9, UsbHost.bak = 9f515228; not yet boot-tested). nxtemp still demand-start (ask user about auto-start).
- 2026-11-29 14:33 Wi-Fi started (user). drivers/nxpeek (signed, not yet deployed) + drivers/peek.py: register read/write from Windows without reboots. First read-only pass once online: copy nxpeek.sys to C:\Windows\System32\drivers\, then
  python drivers/peek.py 16b000:40 16c000:10 152000:60 0f110000:2 0f112000:2 0f113000:2 0f166000:2 0f167000:2 0f168000:2   (GCC PCIe0 core/PHY GDSC + votes, TLMM WLAN_EN16/SW18/19/PERST102/CLKREQ103/WAKE104)
  Do NOT read PARF 0x1c00000 until GDSC + clocks are confirmed on. Refs: patches/linux/7.3/0059,0060,0096; dt/live.dts pcie@1c00000 (has PHY init table), cnss-peach node.
- 2026-11-29 14:33 phone: USB works after the 14:18 restart, tether flaky; nxtemp auto-start not yet verified.
- 2026-11-29 14:37 Wi-Fi read-only pass (live/wifi1/gcc.txt, nxpeek works): PCIe0 fully OFF: core GDSCR 0x16b004=0222f801 (SW_COLLAPSE=1, PWR_ON=0), PHY GDSCR 0x16c000=02222801; WLAN_EN gpio16 CFG=1 IO=0 (input pull-down); PERST102 CFG=1 IO=0; CLKREQ103 CFG=3 IO=1; WAKE104 CFG=1 IO=1. Next: GCC PCIe0 clock offsets (upstream gcc-sm8750.c), WLAN rails via RPMh, then GDSC+clocks+PHY from Windows; don't touch PARF until GDSC/clocks on.
- 2026-11-29 14:37 VERIFIED: nxtemp auto-starts at boot (running, auto mode). USB loss at 14:28 = Windows xHCI "stop endpoint unhandled completion code" -> controller reset, USB dead until restart (tether was flapping).
- 2026-11-29 GCC pcie0 (upstream gcc-sm8750.c): GDSC vote 0x15214c BIT0=core BIT2=phy (votable; poll CFG_GDSCR 16b008/16c004 bit16); clk votes 0x152008 bits0-6, 0x152000 bits 11,12,19,20,22; BCR 16b000, PHY_BCR 16c01c. Step 1 = clear vote bits 0,2.
- 2026-11-29 14:37 MILESTONE: from Windows, PCIe0 GDSCs on (15214c 7->2; CFG_GDSCR 04070000), clocks on (152000=00783d7f, 152008=423c43ff; CBCRs 0x16b01c..64 = 08000000 running), PARF readable: 1c00000=2000361c, 1c00040=00000900, DEVICE_TYPE 1c01000=0, LTSSM 1c001b0=0, CESTA 1c02c48=80000000. No crash. Not persistent (reboot resets). Next: PCIe PHY analog rails + WLAN rails (RPMh), PHY BCR + init table (dt/live.dts pcie@1c00000 qcom,phy-sequence, status off 0x414 bit 6, power-down 0x440), RC mode, then PERST/WLAN_EN16 + LTSSM.
- 2026-11-29 ~15:00 PHY stuck: drivers/pcie_up.py power|phy|status (TCSR clkref 0x0f204008=1, rchng 100MHz, PERST low, BCR+PHY_BCR+NOCSR 0x16c020, RC mode, PARF SYS_CTRL 0x365E, pipe mux 16b080=0, 128-entry DT PHY table) -> PCS status 0x1c06414 stays 0x86 (PHYSTATUS=not ready). Writes stick, no crash. Also tried: WLAN_EN high (chip stays dead: CLKREQ high, SW_CTRL low -> its rails are off), CLKREQ pin func1 + PARF 0x2b0 override. Untried: verify/vote PHY analog LDOs via RPMh (MTP: vdda-phy L1F 0.88, pll L3G 1.2; cmd-db 0x81c60000, apps RSC 0x16500000), compare DT PHY table with upstream sm8750_qmp_gen3x2 tables + pciephy_v7 status layout, CESTA (pcie_sm 0x1d07000) sequence.
- 2026-11-29 MILESTONE: RPMh from Windows works (drivers/rpmh.py: RSC v3.0 at 0x16520000, TCS0 at +0xd00, read+write; drivers/cmddb.py -> live/wifi1/cmddb.bin). PCIe PHY rails ldof1 (880) + ldog3 (1200) + ldoi3 were ALREADY on. WLAN POWERED: smpd4/smpf5 876mV, smpg3 1860, smpi7 1312, ldok6 1800 (ldof2/f3 already on) + WLAN_EN gpio16 high -> CLKREQ#103 low, SW_CTRL gpio18/19 high (chip alive; before: CLKREQ high, 18/19 low). Powered off again after test.
- PHY still 0x86 with chip powered; all GCC clocks + TCSR clkref on. Remaining ideas: diff DT phy table vs upstream sm8750_qmp_gen3x2 tables (v8 registers); try upstream table; CESTA (pcie_sm 0x1d07000) sequence; PCS_MISC settings.
- 2026-11-29 PHY compare: DT table == Linux sm8750_qmp_gen3x2 (drivers/phy_linux.py) except DT 0x5e4=f vs Linux 0x5e0=f, DT extra 0x1800=0, 0x8f8=1f. drivers/pcie_linux.py (Linux order + Linux table, no-CSR reset 6c020 / 6c028 / both) -> 0x1c06414 still 0x86. Settings ruled out (as far as tried). Unexplored: CX/MX corner vote (RPMh ARC), CESTA pcie_sm programming, refgen block, capturing Android's working register state (GCC/PARF/PHY dump with Wi-Fi up via root /dev/mem or a module) and diffing - best next lead. Wi-Fi parked pending user.
- 2026-11-29 ~15:00 ANDROID CAPTURE (live/wifi_android; device has 17CB:110E rev 01, root port 17CB:011C, link Gen2 x1): all 128 DT PHY table regs IDENTICAL on working link; PCS status 0x414=0x84 (ours 0x86). Differences seen: rchng RCG 6b06c=00100001 (XO) vs our 100608 100MHz(GPLL0 even) <- top suspect, pcie_up.py now uses XO; PARF 2c48=80000009 (CESTA) ; PARF 1b0=111. drivers/android_phy.py parses dumps. Capture method: su, mount debugfs; GCC regmap read with dd bs=17 skip=addr/4 (reading the whole file REBOOTS the phone); pci-msm rc_sel=1, base_sel 1 parf/2 phy, wr_offset, case 11.
- 2026-11-29 ~15:05 retest with XO rchng (+ chip powered, + Android PARF values 174/1a8/24/20/28/224/350/358/35c): PHY still 0x86. Full compare (drivers/diff_phy.py, diff_gcc.py; live/wifi1/diff_phy.txt): 59/2048 PHY regs differ (mostly status: 418 20/1, 420 0/6, 428 0/38); GCC same except 10068 (aggre noc gated), 52000/52008 votes, 52010 bit16 + 52020 bit4 set only on ours (unknown, untouched). Apps RPMh votes cx.lvl=5 mx.lvl=5 xo.lvl=3 already. WIFI PARKED. If resumed: CESTA (pcie_sm 0x1d07000 sequence, captured in pcie_base7.txt) votes resources Android-side; try programming it, or chainload measurement right after Linux leaves PCIe up (retained state).
- 2026-11-29 last try (drivers/tries.py, live/wifi1/tries.txt): higher corners (cx/mx 6, mxc 6, lcx/lmx 3), Android GCC bits (52010 b16, 52020 b4), no core reset, late pipe mux, no resets, restart only -> all 414=86 418=20. Votes restored, WLAN off. WIFI PARKED.
- 2026-11-29 ~15:15 resumed Wi-Fi (user): re/pcie (pci-msm disasm: num_clk 0, CESTA/CRM pcie_crm 0x1d01000 votes; DT reset idx 6/9 = 6b000/6c01c, same as ours); oneplus-open-windows g289 (SM8550 Wi-Fi working; has NPA "/pmic/client/pcie0", vdd_cx/mx, ICB votes; pipe clk after PHY table). Tried pipe-clk-after-table (pipe_order.py) and UEFI NPA pcie0 vote (UsbHost PcieVote, one-shot \EFI\nx\pcievote, request Success), PHY rails on, ldoi1/ldom1 on: 0x1c06414 still 0x86. RPMh notes: use TCS0 (TCS1 completes but reads 0); NEVER read non-apps resources (ldob*) in batch - wedges TCS until reboot. Untried: NoC (ICB) bandwidth votes, CRM/CESTA programming, and the discriminator: run OUR sequence under Android (small kernel module after powering PCIe0 down) - ready there => missing environment; not ready => our sequence is wrong.
- 2026-11-29 ~15:30 ANDROID EXPERIMENTS: drivers/nxpeek_ko (build: WSL, ~/kernel/gki/common out, toolchain/clang-r510928, CONFIG_DEBUG_INFO_BTF_MODULES=; loads unsigned via insmod, ops= param), android_test.py, android_replay.py. Our sequence ALSO fails inside Android (Wi-Fi off) -> bug/missing piece, not Windows. rwmmio trace of a real link start (live/wifi_android/trace.txt, seq.txt): WLAN rails, gpio16, perst/clkreq/wake pins, PHY GDSC vote, pcie_crm writes (crm_v2 at 0x1d01000 base region), core+phy BCR, PARF 2c48=80000009 + PARF cfg, PHY table, 400=0, 444=3 -> ready <12ms; NO software clock enables. Replaying the exact PARF+PHY writes -> still 0x86. Replaying the crm writes -> registers don't change (values unchanged; CRM unclocked or needs its driver's enable first). Next: make pcie_crm accept writes (reverse crm_v2.ko init / its clock <0x41>), or find what mainline Linux does on SM8750 that we lack (it works there without CRM).
- 2026-11-29 ~15:35 Android restored (Wi-Fi on, scan-always on, test files removed). First look at crm-v2.ko (re/pcie/crm.dis): crm_write_pwr_states writes per resource/state into a channel and "Flush:"es; channel status read & 1; also crm_switch_channel. My raw replay likely missed the channel/flush handling. Next if resumed: decode crm_write_pwr_states + crm_switch_channel register math and replay properly.
- 2026-11-29 ~16:00 CORRECTION: PCIe PHY was NEVER stuck. Ready = 0x1c06414 bit 6 CLEAR (pci-msm disasm: loop while (status>>6)&1). In Android: before PHY start 0x40, after replay 0x86 = READY (0x84 seen with link up only differs in bit 1). All earlier "0x86 not ready" verdicts and CESTA/CRM theory were my misread. Next: drivers/pcie_link.py from Windows (WLAN power, PHY, DBI, PERST, LTSSM, iATU, read 17CB:110E), then PCIe host in ACPI (UEFI does bring-up).
- 2026-11-29 ~16:30 pcie_link.py from Windows: PHY ready, root port 17CB:011C readable, chip SW_CTRL follows WLAN_EN; LTSSM stays Detect.Quiet (0x728&0x3f=0). Host DBI/PARF match Android. vddio1p2(ldof2)/vddio(ldof3) were never enabled by our script (assumed on) - added. RPMh TCS wedged by earlier clka reads (status 0x1 forever) -> restart; never read clka*.
- 2026-11-29 ~17:00 *** PCIe LINK UP FROM WINDOWS, CHIP 17CB:110E READ *** (live/wifi1/link4.txt; LTSSM 0x111, PHY 0x84, ep class 028000, BAR0 64-bit). Missing piece = WLAN ref clock RPMh RF_CLK1 (clka1 0x45000: write +4=1, never read). drivers/pcie_link.py all is the full recipe. Next: iATU ECAM (shift) for bus 1, UEFI does bring-up before Windows, ACPI PCI0 (PNP0A08, MCFG base 0x40000000 bus 1-1, mem 0x40300000-0x43ffffff, INTA-D GSIV 181-184).
- 2026-11-29 ~18:00 *** WI-FI CHIP ENUMERATED IN WINDOWS *** PCI\VEN_17CB&DEV_110E&SUBSYS_110E17CB&REV_01 "Network Controller" (no driver). Recipe: UsbHost.efi PcieUp (PcieSeq.h from drivers/pcie_gen.py; needs \EFI\nx\pcie-once or \EFI\nx\pcie), DSDT PCIE=1, install MCFG (firmware publishes none), root bus = 1 (root port gives code 12 when exposed). ESP UsbHost.efi=39f54236, UsbHost.bak=91a458c4 (pre-PCIe). OPEN: in that boot USB did not work (user force-restarted); one sample, cause unknown (USB has also died randomly before). Retest with tools/win/nxhb.ps1 heartbeat logger (task nxhb).
- 2026-11-29 ~18:10 GOAL MET: second root-bus-1 PCIe boot: chip present (code 28, no driver), USB + RNDIS + network OK (nxhb.log). So USB death in the previous one is not repeatable evidence (1 of 2). PCIe still one-shot; persistent = create ESP \EFI\nx\pcie (ask user). Logger task nxhb still installed (schtasks /Delete /TN nxhb /F to remove). Restoring pre-PCIe boot app = copy \EFI\nx\UsbHost.bak over UsbHost.efi.
- 2026-11-29 ~16:10 user: keep PCIe ONE-SHOT until there are drivers. Driver work handed to ChatGPT (Codex app): wifi/drv/BRIEF.md, finishes with wifi/drv/done. Wi-Fi firmware extracted read-only from modem_a (disk 4 part 6; live/parts/modem_a.img sha 384a6ce5, files in wifi/fw/peach). NEW BLOCKER for any driver: endpoint supports only MSI/MSI-X (32), but MADT has no ITS entry (only GICC x8, GICD v3) and there is no IORT -> firmware tables needed before interrupts work.
- 2026-11-29 ~16:30 ChatGPT stage 1 reviewed (wifi/drv): UsbHostPeach.efi (one-shot \EFI\nx\peach-msi-once: MADT+ITS 0x16040000, IORT RID 0100->1401) and KMDF probe nxpeach (BAR0 window 0x3278, SoC version, 32 MSI, DMA buffer; no firmware). Builder accepts the live MADT (live/wifi1/APIC.bin), checker + iasl OK. Added by me: stock BDF->SID writes (PARF 0x2000 table, 0x2c00=0, 0x2054=0x01000100) in drivers/pcie_gen.py -> PcieSeq.h (.v1 = before); rebuilt UsbHostPeach.efi=41951682 (ChatGPT's = .chatgpt). NOTHING run on hardware. Test plan: install UsbHostPeach as UsbHost.efi (keep 39f54236 as backup; no UEFI shell needed), boot 1 pcie-once, boot 2 +peach-msi-once, then install probe. Hang -> force restart (flags already consumed). Waiting for user's OK to restart.
- 2026-11-29 ~16:40 HARDWARE TEST (user OK'd): boot1 (UsbHostPeach, tables off) OK; boot2 (MADT+ITS + IORT) Windows boots, UFS/USB/RNDIS OK, captures wifi/drv/captures/. nxpeach install in boot2: first refused (publisher untrusted) -> added cert D26B8FAA... to phone LocalMachine Root + TrustedPublisher (still there); second install -> HARD HANG at "Starting device" (no bugcheck, no dump, registry breadcrumbs unflushed/lost). User force restarted; driver package deleted (pnputil, oem3). ESP UsbHost.efi now = 41951682 (same behaviour without flags; previous = \EFI\nx\UsbHost.pcie 39f54236). nxpeach now ZwFlushKey's a step-* breadcrumb before each hardware touch (rebuilt+signed; original = .chatgpt). Next: one PCIe boot with tables OFF + this driver to separate MMIO hang from interrupt-connect hang (needs user's OK; may need force restart).
- 2026-11-29 16:41 boot3 (tables off, rebuilt nxpeach 099535db): certs had NOT survived the hang (re-added: Root + TrustedPublisher); install OK (oem3) but code 12 = no message controller, driver never started, chip not touched. Set device MSISupported=0 (chip has no line interrupt) so it can start memory-only; restart-device refused (pending reboot). NEXT: reboot with \EFI\nx\pcie-once (tools/win/peach.sh boot) -> driver loads at boot -> read Services\nxpeach\Parameters Phase. Phone went offline ~17:00 (checked 19:01). Afterwards: pnputil /delete-driver (exact oemNN), remove certs D26B8FAA... if no longer needed.
- 2026-11-30 ~18:35 TEST (tables off, chip on): nxpeach still code 12 / C0000018. cfgmgr32 requirement list (tools/win/logconf.ps1): mem 2 MB + 32 KB (BAR0, BAR2 both 64-bit non-prefetch) + 32 MSI descriptors; MSISupported=0 is ignored (chip has no INTx pin) -> without ITS tables the driver can never start; the conflict is the interrupt arbiter, not memory. Driver package deleted again.
- MANUAL BAR TEST via nxpeek (endpoint BAR0 set by hand, mem enable, restored after): every MEM read returns FFFFFFFF, no hang. Endpoint DevSta URD set by each read; root port secondary status Received Master Abort -> the ENDPOINT answers Unsupported Request. Same with an extra iATU MEM region (region 2, 0x40300000-0x43FFFFFF identity, now disabled again) and with BAR at 0x01000000. Android programs only the CFG0 iATU region (MEM passthrough), so the route is not the difference. Open: why Peach rejects BAR reads in our link state (missing pci-msm/ath12k step before BAR access?). So the boot2 hang was likely NOT the BAR read (that returns all-ones, which nxpeach handles) -> suspect interrupt connect with the ITS tables.
- 2026-11-30 USER GOAL: the PD multiport adapter (Ethernet, USB, HDMI, PD charging) must work in Windows. Path: ADSP boot (PAS via TZ) -> glink -> pmic_glink (battery/charging, UCSI for PD data-role swap + VBUS, DP altmode) -> USB/Ethernet on the adapter; HDMI also needs combo PHY DP mode + own MDSS DP display driver. Order after Wi-Fi: ADSP first.
- 2026-11-30 ~19:00 ChatGPT round 2 (wifi/drv/BAR-ITS.md, nxpeach 0.2.0.0 staged modes, TEST.md) reviewed.
  *** BAR UR SOLVED ***: driverless chip sat in D3hot (EP 0x44 = 0x0b); D3hot must answer UR. With w:40100044=8 (D0) + BAR2 0x40300004 + BAR0 0x40400004 + cmd 0x402: no URD, MHI 0x00=0x100, 0x28=0x100, window 0x3278=0x40000000, SoC version via window 0x40000036 @ BAR+0x80000 = 0x40210200 (peach v2.0). Endpoint restored (D3hot, BARs 0, cmd 0).
  GIC read-only: GICD PIDR2 0x30 (v3), TYPER 0xf96b011f (LPIS=1), GICR0 TYPER PLPIS=1, ITS PIDR2 0x30 (readable). Then one batch (GITS_CTLR/IIDR/TYPER, GICR1-7 TYPER at 0x160c0000.., CBASER/CWRITER/CREADR, BASER0-7, GICR0 CTLR) -> BSOD WHEA_UNCORRECTABLE_ERROR 0x124 (SError), no auto-reboot; offending address unknown (check WHEA event). NEVER batch these again; one read per call. Suspect GICR frames 1-7 (MADT says n*0x40000 stride - may be wrong for this GIC-700, or powered-down CPU) or ITS BASER.
- 2026-11-30 ~19:15 WHEA 0x124 decoded from minidump (live/wifi1/crash/113026-3718-01.dmp, CPER section 0): fault address 0x16040000 = GITS_CTLR. ITS PIDR2 page (0x1604ffe8) reads OK, control page SErrors from EL1 -> ITS NOT usable by Windows as-is (likely hypervisor stage-2); this explains the nxpeach-start hang with MADT ITS. Do NOT arm peach-msi-once again.
  Alternative MSI route: DesignWare internal MSI receiver (DBI 0x820 addr lo/hi, 0x828+ enable/mask/status per 32 vectors) raising SPIs msi0..7 = SPI 141..148 (mainline sm8750.dtsi, unverified locally; global = SPI 140). Windows side: nxpeach filters MSI out of its resource requirements, an SSDT device carries GSIV 173 (SPI 141), driver programs the endpoint MSI cap itself.
  MISTAKE 19:15: read ECAM (0x40100000/0x40000820) in a boot WITHOUT pcie-once -> PCIe0 unpowered -> bus hang -> ZTE memory-dump mode (user restart). RULE: check that the chip enumerates (pnputil) before any 0x40000000/0x01c00000 access.
- 2026-11-30 19:05 pcie-once boot: chip enumerated; DBI iMSI regs 0x820..0x840 all 0, 0x820/0x828 writable (restored 0). Round 3 to ChatGPT: wifi/drv/BRIEF3.md (iMSI route, SSDT GSIV 173 behind peach-imsi-once, nxpeach 0.3), watcher on done3.
- 2026-11-30 GPU research: gpu/RESEARCH.md. Chip 0x44050001 (A830 v2, gen8_0_1) is in Mesa main (a8xx_gen1). Template: refs/oneplus-open-windows topazgpu-opt2 + turnip-wddm (SM8550/A740, MIT) = accelerated DWM + Vulkan/Zink/DXVK on Windows since 2026-11-25. Route B (own KMD + Mesa) chosen; Mesa main dropped d3d10umd (forward-port or DXVK-based UMD). Same repo: battery/PD charging/sensors references for ADSP.
- 2026-11-30 CONFIRMED: refs/Project-WyUEFI/uefi/acpi/np05j/Silicon/Qualcomm/Pakala/APIC.dsl line 2 (Thai comment): GIC ITS deliberately removed for Win11 ARM64 under Android EL1/Gunyah, 'same as Qualcomm Kailua' -> ITS unusable from Windows on these SoCs by design; PCIe MSI must go through the DWC internal MSI receiver (round 3). User: Wi-Fi first (remote access over Wi-Fi so USB can stay on the PC for recovery), GPU stage 1 waits.
- 2026-11-30 ~19:50 *** nxpeach STARTS (problem 0) WITH AN MSI, NO ITS *** Chain of findings:
  1. Filter removing all MSI descriptors -> PCI.sys start 0xC0000366 instantly; line GSIV (173/181) in requirements -> code 12 (arbiter refuses lines for this PCI device).
  2. Windows HAL has no ITS-free MSI unless a MADT GIC MSI Frame exists (ntkrnlmp.pdb: HalpGic3V2MLines, HalpAllocateMsiLines). wifi/drv/PeachV2m.h (one-shot \EFI\nx\peach-v2m-once, build: wifi/drv/build_v2m.sh + stage_v2m.py -> UsbHostPeachV2m.efi 36f91b70): ACPI-NVS page below 4 GB as frame (D0829000 this boot), MADT type 13 entry SPI base 178 count 1 (flag 1), DWC iMSI DBI 0x820 = frame+0x40, bank 5 bit 18 enabled (data 178 -> bank5 -> msi5 line = DT SPI 146 = INTID 178; mainline sm8750 msi0..7 = SPI 141..148, unverified). Result: SystemMsiSupport, code 12 -> device gets 1 MSI once MessageNumberLimit=1 (INF 0.3.1.0 AddReg).
  3. 0xC0000366 = pci.sys PciDeviceStartWorker flag +0x6e8 set by ExpressProcessNewPort: ExpressValidateFabricTopology rejects a type-0 endpoint with no Express port above it (types 4/9/10 allowed on a root bus). Exposing the root port (bus 0, MSI cap unlinked via DBI_RO_WR_EN 0x8BC, slot bit cleared, window 0x40400000+) got the root port PDO started but its bus FDO start failed 0xC0000034 (BusPowerRegisterPep/PoFxRegisterDevice or PciBridgeStart; NX_V2M_EXPOSE_RP=0 now).
  4. FIX: PCI0._OSC "And(CTRL,0x15,CTRL)" patched to 0x00 (no native PCIe cap control) -> pci.sys takes ExpressInitializeNewCompatibilityPort (no topology check) -> START OK.
  Driver report: InterruptResources 1 (MessageCount 1, vector 0xA01, flags 7), BAR0 0x43E00000, BAR2 0x43DF8000, SocVersion 0x40210200, window 0x40000036. EP cmd 0x406 (MEM+BME), D0. MSI cap still unprogrammed (programmed at interrupt connect). ESP UsbHost.efi = 36f91b70 (v2m); previous = UsbHost.peach41.efi (41951682). Driver nxpeach 0.3.1.0 (LineGsiv=1 keep, mode 0). Next: connect the message interrupt in the PCI FDO (ISR W1C DBI 0x86C bit 18), prove delivery, then MHI/firmware.
- 2026-11-30 19:50 Round 4 to ChatGPT (wifi/drv/BRIEF4.md): connect the MSI in the PCI FDO (ISR W1C DBI 0x86C bit 18), then first BHI step (SBL image via common buffer) as MSI + DMA/SMMU test; watcher on done4. Phone: current boot has nxpeach running in mode 0; ESP app = v2m build 36f91b70, no flags armed.
- 2026-11-30 ~20:05 Round 4 (ChatGPT): nxpeach 0.4.0.0 (mode 3 = connect PCI MSI + ISR W1C DBI 0x86C bit18; mode 4 = one-shot BHI of first 512 KB amss20.bin, BhiArm). Mode 3 run 1: driver stopped itself "native-msi-route-mismatch": pci.sys never programs the endpoint MSI capability on this platform (Msi50 0x030A7005 disabled, address 0) although HalpGic3GenerateMessage can build address/data from the v2m frame. ~1-2 min later the phone went to ZTE memory-dump mode (cause unknown; no minidump). Fix 0.4.1.0 (owner's agent): after connect the driver programs the cap itself (0x54 = DBI 0x820 = frame+0x40, 0x58 = 178, 0x5c = ~1, enable, MME 0). Mode 3 run 2 (20:11): Phase native-msi-connected, Msi50 0x030B7005, Msi54 0xD0829040, Msi58 178, device OK. Watching for the delayed crash before mode 4. amss20.bin copied to C:\peach-stage1\fw (sha 2453abd6).
- 2026-11-30 20:17 mode 3 boot stable for 6 min (uptime 359 s), no delayed crash -> the earlier dump-mode crash was likely tied to the failed first mode-3 start. Stopped here (user away, tether phone unplugged). NEXT: mode 4 (BHI) per wifi/drv/TEST.md: BhiFirmwarePath=C:\peach-stage1\fw\amss20.bin, ImsiMode=4, BhiArm=1, arm pcie-once + peach-v2m-once (tools/win/v2m_boot.ps1), reboot, collect. Phone now: nxpeach 0.4.1.0 mode 3, no flags armed.
- 2026-12-01 ~10:45 mode 4 run 1: worker failed before touching the chip: ZwFlushKey(BhiArm=0) -> 0xC000014D (hive not flushable that early). nxpeach 0.4.2.0: flush retried 10x500 ms, then continue (BhiArmFlushStatus/Tries logged; in practice it succeeded first try).
- 2026-12-01 10:47 mode 4 run 2 (0.4.2.0): FIRST MSI EVENT: IsrCount 1, LastIsrStatus 0x40000 = iMSI bank 5 bit 18 -> INTID 178 (v2m mapping PROVEN). But right after TXDB every BAR read = 0xFFFFFFFF (STATUS_DEVICE_NOT_CONNECTED) and the phone later reset itself (Kernel-Power 41, no dump). Cause: chip DMA unmapped in SMMU.
- 2026-12-01 SMMU facts. Booted tables have NO IORT (NP05J base deletes it "WoA safe") -> Windows never touches the apps SMMU. ntoskrnl has a full SMMUv2 driver: ExtDiscoverSmmu -> CSRT Qualcomm descriptor => QcClient path (we have no CSRT), else generic SmmupProcessIortTable; SmmupConstructPciSourceId = RC node by segment, SID = out + (RID - in). Read-only UEFI dump (PeachSmmu.h, one-shot \EFI\nx\smmu-once, build 98776b6a): reads are safe under Gunyah; sCR0 0x240406 (USFCFG=1: unmatched streams FAULT), IDR0 4C017E84 (NUMSMRG 132), IDR1 60000053 (4 KB pages, 83 CBs), only 4 valid SMRs: SID 0x60 (UFS) -> CB0, 0x40 (USB) -> CB1, 0x800 mask 2 (MDSS) -> CB2, 0x480 -> CB3, all stage-1 CBAR 0x1F000. CB0 must be identity for HLOS RAM (UFS DMAs to Windows buffers by PA).
- 2026-12-01 11:03 nxpeach 0.4.3.0 PeachSmmu(): in mode 4 with Parameters\SmmuShare=1 it adds SMR[free slot 4] = 0x80000000|mask 1<<16|0x1400 (SIDs 0x1400/0x1401) with S2CR copied from the UFS entry (CB0); logs SmmuBefore/After/Result/Gfsr. RESULT: SmmuResult 1, sGFSR 0, **BhiPhase bhi-success** (BHI_STATUS 0x9F2C9919: state 2 + our sequence 0x1F2C9919), MSI delivered (BhiIsrAfter 1), chip stays on the link, system stable. => PCIe link + MSI + DMA all WORK under Windows. Image = first 0x80000 of amss20.bin (SBL/PBL stage), logical addr 0xFF73D000 (= PA). EE still 0 at report time.
  NEXT: round 5 (ChatGPT): MHI bring-up after BHI (EE change to SBL, BHIe for the rest of amss20.bin, MHI ctrl/event rings, then the WLAN firmware stages). Long-term DMA plan: proper IORT/SMMU or keep the shared-CB trick (SMR needs re-adding every boot; done by the driver).
- 2026-12-01 13:06 Round 5 to ChatGPT (wifi/drv/BRIEF5.md): stock-driver check for 17CB:110E, else MHI after BHI (EE change, BHIe, READY->M0, IPCR ch 20/21) in one-MSI mode; watcher on done5. Phone: current boot = v2m mode-4 boot (BHI done), nxpeach 0.4.3.0, SmmuShare=1, BhiArm=0. Tools: tools/win/m4_arm.ps1, m4_report.ps1, acpidump.ps1, v2m_boot.ps1 -Smmu.
- 2026-12-01 Published source + log publicly: https://github.com/devnotcc/nx789j-woa (staging C:\zte\woa-redmagic-public via scratch stage_pub.py whitelist; phone IP/SSH key/hostname scrubbed to placeholders; no stock/MS binaries, dumps, refs, keys; CREDITS.md). Re-publish = re-run the whitelist copy + same scrub, then commit there.
- 2026-12-01 ~13:20 Round 5 (ChatGPT): nxpeach 0.5.0.0 mode 5 = BHI + MHI READY/M0 + 13-segment BHIe of amss20.bin + IPCR 20/21 + RX capture, one MSI. No public Windows driver for 17CB:110E found.
- 2026-12-01 13:25 MODE 5 RUN 1: READY 11 ms, M0 12 ms, BHIe complete 420 ms (0x80000001), **EE=2 AMSS (mission mode) 473 ms**, IPCR 20/21 started, first packet = QRTR v1 HELLO from node 7. Then EE=3 RDDM ~496 ms, MHISTATUS 0xFF05 (SYS_ERR). Windows stable.
- 2026-12-01 Sleep clock: boot app (tools/usbhost UsbHost.c WcnSleepClk(), every Windows boot, before PcieUp; ESP build b04ae59b, prev kept as UsbHost.prev.efi) sets PMK8550 SID0 GPIO3 (0xBA40..46) = 01 00 05 02 03 80 (was 00 00 04 00 01 80 input/pull-down) per stock DT alt_sleep_clk + oneplus OpenWcnSleepClk. Runs 2+3: same assert. Run 3 asserted before channel 20 start => autonomous ~20-40 ms after AMSS.
- 2026-12-01 nxpeach 0.5.1.0 (owner): MhiBhiAtEnd capture. After assert: 0x128 EE 3, 0x130 0x3086, 0x138/13c CAFECACE (RDDM cookie), no file/line. tools/win/m5_arm.ps1, m5_dump.ps1.
- 2026-12-01 Round 6 to ChatGPT (wifi/drv/BRIEF6.md): RDDM ramdump capture + decoder, diff vs stock Android bring-up (BHI boot args 0x284..0x294 never written, WLAON/SoC writes, time sync, clocks), bisect switches. Watcher on done6.
- 2026-12-01 ~13:45 Round 6 (ChatGPT): nxpeach 0.6.0.0: opt-in RDDM BHIe RX capture (MhiRddm), decode_rddm.py, ANDROID-DIFF.md + ANDROID-ACTIONS.tsv (stock sequence: rails, BAR0 0xa34/0xa3c writes, L1SS, RDDM vector at +33.5 ms), bisect switches.
- 2026-12-01 13:55 **FIRMWARE STABLE IN MISSION MODE**: mode 5 + MhiRddm=1 (RDDM RX vector programmed before BHI, as Android does) -> no assert, EE 2 / MHISTATUS 0x201 for the full 10 s window, QRTR HELLO from node 7 received. => Peach asserts ~30 ms after AMSS when no RDDM buffer is registered; that was the whole "crash". tools/win/m6_arm.ps1.
- 2026-12-01 Round 7 to ChatGPT (BRIEF7.md): RDDM setup unconditional, QRTR host node + QMI WLFW (host cap, fw mem, target cap, BDF bdwlan.<id>, M3) up to FW ready; data-path design note. Watcher on done7.
- 2026-12-01 ~14:05 Round 7 (ChatGPT): nxpeach 0.7.0.0 mode 6 = QRTR host node + QMI WLFW to FW ready; RDDM prearm mandatory. tools/win/m7_arm.ps1, m7_dump.ps1; fw assets regdb.bin, aux_ucode20.elf, bdwlan.e* copied to C:\peach-stage1\fw.
- 2026-12-01 14:10-14:40 Mode 6 runs: QRTR HELLO + WLFW discovery (node 7 port 1 inst 0x101), IND_REGISTER + HOST_CAP OK; fw WLAN.GNG.1.0-03392.3 (7880.wlanfw.eval_v2). Memory request: type1 0x710000, type4 0x3f4000, type 0xb 0x1000. 0.7.1.0 (owner: allow types 8/0xb) -> response sent -> FIRMWARE ASSERT (cmnos_assert_patched.c:604, "Asserted in:0x1a81a10:0x188ce90, line#1073"), RDDM saved (live/wifi_mode6/run2,run3). 0.7.2.0 full MHI DMA window: same. 0.7.3.0 all DMA capped < 0xb0000000 (Android IOVA window): 7 MB segment cannot be allocated, no response, fw healthy.
- 2026-12-01 Round 8 to ChatGPT (BRIEF8.md): chunked/delayed memory response + switchable address window, per-type semantics, TME/M3 needs, assert location. Watcher on done8.
- 2026-12-01 ~14:45 Round 8 (ChatGPT): 0.8.0.0 delayed/second-layout memory response, QmiMemMax/QmiMemAlign, PHY M3 = phy_ucode20.elf. Dumps decode as 12-entry RDDM tables; assert line 1073 = CALDB (type 4) mapping rejection.
- 2026-12-01 14:50-15:05 Owner fixes + runs: 0.8.0.0 IPCR ch20 START timed out (ring DMA cap); 0.8.0.1 transport DMA back to full 32-bit -> **memory response ACCEPTED** (64 KiB aligned, < 0xb0000000), MEM_READY, TARGET_CAP (soc 0x40210200, no board TLV); 0.8.0.2 board id default 0xFF -> REGDB + BDF (bdwlan.eff) + M3 (phy_ucode20.elf) + AUX all accepted, but no FW_READY in 20 s. TME-L: /image/tmel_peach_20.elf extracted from live/parts/modem_a.img (sha 978CB036...), TME request -> result 1 error 0x53 (power restriction; needs PDC/AOP votes per Peach patch 0078). tools/win/m8_arm.ps1, regfind.ps1.
- 2026-12-01 Round 9 to ChatGPT (BRIEF9.md): TME-L error 0x53, PDC/AOP votes, FW_READY blockers. Watcher on done9.
- 2026-12-01 ~15:20 Round 9 (ChatGPT): 0.9.0.0: QmiTmeContinue53, QmiQdssConfig (qdss_trace_config_v2.cfg), QmiCalIndications, QmiReadyWaitMs; PEACH-PDC.md (four S5F AOP votes via AOSS QMP, UEFI spec; not implemented yet). 0x53 = QMI_ERR_HARDWARE_RESTRICTED; stock CNSS continues past it.
- 2026-12-01 15:40 **WIFI FIRMWARE INIT DONE**: 0.9.0.0 mode 6 with QmiTmeContinue53=1, QmiQdssConfig=1, QmiCalIndications=1, QmiReadyWaitMs=60000 -> TME-L restricted (outcome 4, continued), REGDB/BDF bdwlan.eff/M3 phy_ucode20/AUX/QDSS v2 all accepted, **FW_INIT_DONE (0x38)**, MhiPhase mhi-wlfw-ready, chip healthy. Likely decisive: QDSS config after AUX (previous run without it waited 20 s). Bisect pending. tools/win/m9_arm.ps1 -Tme53 1 -Qdss 1 -Cal 1 -ReadyMs 60000.
- OPEN: IPCR channel 20 START intermittently times out (2 of last 4 boots, also with full-range DMA): one IRQ, no command completion -> lost/raced event; needs fix/retry.
- 2026-12-01 ~16:10 Round 10 (ChatGPT): 0.10.0.0: START rescans all rings + one re-ring, mode 6 defaults = proven WLFW switches, mode 7 = WLAN_INI/CFG/MODE ON + polled CE/HTC/WMI to service ready. DATA-PATH.md has the Windows station plan.
- 2026-12-01 16:20 **WMI UP**: mode 7 first run: channel START ok, WLAN_MODE ON accepted, CE programmed (window 0x40000037), HTC ready (2 credits x 0x880), HTT ep1 + WMI ep2 connected, **WMI SERVICE_READY received** (service bitmap, 2 RF chains, phy caps 3, 256 TX MSDU desc). Then WmiNtStatus 0xC0000186 at wmi-service-ready, no SERVICE_READY_EXT, MAC not yet known; chip healthy. tools/win/m10_arm.ps1 [-Mode 6|7].
- 2026-12-01 Round 11 to ChatGPT (BRIEF11.md): service-ready-ext handling, WMI_INIT (host mem + DP/REO rings), WMI READY + MAC, START reliability stats. Watcher on done11.
- 2026-12-01 16:24 ChatGPT ran out of usage before doing round 11 (no files changed after BRIEF11, no done11). Round 11 handed to Gemini in Antigravity (project woa-redmagic, Gemini 4 Carbon, Turbo; window on monitor VX24G1-HD, message box ~(658,713)), same rules + explicit no-ssh/no-phone. Watcher on done11 unchanged.
- 2026-12-01 17:17 Round 11: Gemini (Antigravity) wrote 0.11.0.0 (peach_dp.c DP/REO/WBM/TCL rings, SERVICE_READY_EXT/EXT2,
  WMI_INIT) and ran out of usage before docs/done11; I built, signed and tested it. **WMI READY on the first run**:
  init status 0, MAC 00:03:7f:xx:xx:xx, 2 PHYs, 2 HW modes, chip healthy. Wi-Fi control plane is up under Windows.
  Next: vdev create + scan (WMI), then the Windows network driver (DATA-PATH.md).
- 2026-12-01 18:12 Round 12 to ChatGPT (BRIEF12.md): ImsiMode 8 = STA vdev + first scan, BSS list in registry (ScanList), 0.12.0.0. Watcher on done12.
- 2026-12-01 18:40 Round 12 (ChatGPT 0.12.0.0 + owner 0.12.0.1: DBS accepted for HW mode 5, REG ext rules tag 0x260): mode 8 scan RUNS ON AIR (US, 39 ch, 2412..5745 visited) but MgmtSeen=0 and firmware asserts (cmnos_assert_patched.c line 3356, RDDM live/wifi_mode8). Cause: no HTT messages at all (no version req / SRING_SETUP / rx filter). Round 13 to ChatGPT (BRIEF13.md). Note: peach_reinstall wipes Parameters when the device isn't started; re-arm after reinstall and set LineGsiv 0.
- 2026-12-01 19:01 Round 13 (ChatGPT 0.13.0.0, HTT v3 + RX rings/filters): **FIRST WI-FI SCAN UNDER WINDOWS**: scan completes, 5 BSS with SSID/RSSI/security, chip healthy. Only 6 frames, all 2.4 GHz -> next: RX replenish / 5 GHz, then connect (WPA2).
- 2026-12-01 19:03 Round 14 to ChatGPT (BRIEF14.md): RX refill/reuse, 0x1d011 events, 5 GHz scan, ScanRepeat, 0.14.0.0. Watcher on done14.
- 2026-12-01 19:19 Round 14 (0.14.0.0): RX reuse works, ScanRepeat 2 ok, chip healthy; HttMgmtMirror=1 (new default) -> 0 frames (DMA buffers return but parser accepts none); HttMgmtMirror=0 -> 7 WMI frames, 5 BSS, 2.4 GHz only. Round 15 to ChatGPT (BRIEF15.md). Phone ssh shell is PowerShell: no '&' chaining in reg commands.
- 2026-12-01 19:35 Round 15 (ChatGPT 0.15.0.0: RXDMA ring 186 decode, mirror default 0, ScanBand) + owner 0.15.0.1: channel reg_info_2 MAX_TX_PWR was 0 (probes likely never sent) + ALLOW_HE. Built/signed, not yet on phone (phone in Android).
- 2026-12-02 19:08 0.15.0.1 (chan MAX_TX_PWR + ALLOW_HE) / 0.15.0.2 (ScanHwModeId) on phone: all scans complete, healthy, but 5 GHz never receives anything (DBS, SINGLE, ScanBand=5, bdwlan.elf all tried; .eff restored); mirror path rejects ring-186 buffers (reason 1); survey zero. Round 16 to ChatGPT (BRIEF16: decode 0x1d011 fw log, ring-186, ath12k post-READY diff). tools/win/scanrun.sh = arm+reboot+summary. Note peach_reinstall sometimes leaves the old version: verify DriverVersion before a run.
- 2026-12-02 ~20:00 Wi-Fi 5 GHz: firmware log decoded (Data20.msc). Country US accepted (RegDmn 234) but no 5 GHz.
  5 GHz dwells: probes transmitted, rx frame time zero (RX deaf). Leads: cnss2 host-cap MLO TLVs (0.16.0.6 switch
  `QmiHostCapMlo`, untested), CTL regDmn 0 / Board_ID 0, coex UWB error 0x80, WMAC1_DIS. BRIEF17 written (not sent,
  PC was locked). Phone went offline (no ssh/ping) at ~20:00 after the 0.16.0.5 runs.

## 2026-12-04 Next: ADSP -> battery % + charging (user priority, Wi-Fi now frees the USB port)
- Our UEFI already ships PILDxe, PILProxyDxe, GlinkDxe, PmicGlinkDxe (pakala). PILDxe works (it tried pil-SPSS: partition not found).
  UEFI charging today = QcomChargerDxeLA, direct PMIC, NO ADSP; it logs "ChargerPlatform_Init Enabled WDOG" -> suspect the
  charger watchdog expires in Windows (nobody pets it) = why the phone does not charge in Windows. Verify.
- Path (same as OnePlus Open, refs/oneplus-open-windows G105..G180 + drivers/charger/OpenChargerKeeper):
  1. Get adsp.mdt/.bNN + adsp_dtb from the Android firmware partition (read-only).
  2. Tile app (UsbHost.efi) asks PILDxe to load+auth ADSP before ExitBootServices (PAS via TZ, no partition writes).
  3. Windows KMDF driver: SMEM/IPCC GLINK -> pmic_glink battmgr (SOC, voltage, temp, charge status) -> Battery miniclass
     so Windows shows %; ADSP does PD negotiation and fast charge itself; later UCSI for the PD dock.
- Quick check first: battery % in Android, Windows on PC USB for 1 h, back to Android, compare.
- 2026-12-05 ~00:15 MILESTONE: ADSP RUNS UNDER WINDOWS, USB-PD fast charge works (user meter 18 V, 2-3 A, ~40 W).
  Boot app UsbHostPeachAdsp.efi (wifi/drv/build_adsp.sh = stage_uefi + stage_v2m + stage_adsp, AdspPil.h, flag \EFI\nx\adsp-once):
  PILDxe protocol {1f4f1da3-4d8d-4894-ba2a-13d3207f9739} rev 0x10005 at image+0x161B8, [1]=ProcessPilImage(CHAR16*),
  [2]=ProcessPilImageExt(cfg*). Stock cfg finds firmware by basic-data type GUID only -> hits Windows C: (LUN0) first -> Load Error.
  Fix: copy cfgs from PILDxe .data (image+0x168C0, 0x238 each, name lowercase CHAR16 at +0xC), PartiLabel(+0x4C)=modem_a,
  PartiGuid(+0x9C) ZEROED (label+guid fails), main PreImage(+0x16C) cleared, Ext(dtb) then Ext(main) -> Success.
  Windows HUNG right after winload when started immediately; a 20 s wait in UEFI after the load fixes it (PILProxyDxe unvote
  timer fires mid-winload otherwise). Auto-arm task re-arms adsp-once after a healthy boot if C:\peach-stage1\adsp.enabled.
  Also fixed autoarm wait (Stopwatch; clock sync jumps Get-Date by hours). Next: Windows GLINK/pmic_glink battmgr driver
  for battery % (ref refs/oneplus-open-windows drivers/charger + OpenBattery).
- 2026-12-05 ~00:50 MILESTONE: BATTERY IN WINDOWS. adsp/nxbatt (WDM root\nxbatt, Class=Battery): SMEM part (host 0,2) size 0x60000,
  items 478 (desc) + 479 (tx 16K) allocated by us under TCSR mutex 3 (0x1F43000), ADSP's 480 (rx 16K) appears; GLINK v1 features=1,
  channel PMIC_RTR_ADSP_APPS opens first try, 6 remote intents; battmgr 0x30/0x32 property gets all answered. Values: capacity
  in 0.01 %, volt uV (2S pack ~8.9 V), curr uA (+ = charging), temp 0.01 C, FullDesign 7050000 uAh (1S-equivalent), SOH 90,
  cycles 229. Battery class (0.2.0.0): mWh = uAh * 3.87 V; Win32_Battery shows "NX789J Battery" 100 %, AC. Arm: Parameters\Arm
  1 = one-shot, 2 = persistent (now 2). Public repo 89951c7. Next: verify on battery (unplugged) that % falls / discharging state;
  TTE; then UCSI/PD dock, audio later.
- 2026-12-05 ~01:10 nxbatt 0.2.1.0: unplugged test OK: battmgr status 2 (discharging), USB offline, curr -164..-292 mA,
  Win32_Battery BatteryStatus 1 (discharging); estimated time = capacity / |V*I| -> EstimatedRunTime 574 min at ~2 W. ADSP boot
  with no charger attached also fine. Capacity still 100 % right after unplug (gauge holds; recheck later).
- 2026-12-05 ~01:30 battery accuracy (tools/win/phone/stress.ps1, live/stress1.txt): 8-core CPU load, ~1.18 A at 8.6 V (~10.2 W),
  10 min. Gauge held 100 % for ~3.5 min, then 99.76 -> 95.51 % in 6.5 min = 0.65 %/min; coulomb expectation (1.18 A pack,
  full 6156 mAh 1S-eq = 3078 mAh pack) = 0.64 %/min -> gauge accurate. Windows % tracks it; runtime estimate ~140 min at 10 W
  is consistent. BattPowerNow (prop 22) only refreshes every few minutes (use V*I). Temp 41 -> 47 C under load.
- 2026-12-05 charging stall = battery JEITA: at 45-47 C battery the ADSP held 5 V ~0.5 A (pack slowly discharging); at 44 C it renegotiated (8.3 V, then 6 V/3 A PPS taper at 95 %+). nxtemp (already auto-start, Start=2) only ran the fan at SoC >= 65 C. nxtemp now also runs the fan while nxbatt BattTemp >= 40 C until <= 36 C (BattOnC10/BattOffC10, out: BattC10, BattHot). Deployed + start=auto; tach 950 Hz, charging 1.5 A. tools/win/phone/fanstat.ps1.
- 2026-12-05 CPU DVFS: nxclk.sys rewritten as a governor (auto-start). Every 40 ms: per-CPU busy from ZwQuerySystemInformation(8), busiest CPU per cluster, lowest SCMI level >= util*cur*1.25 (>=95 % -> top), step-down after 200 ms hold, max 4 levels/step; thermal cap from TSENS read directly every 250 ms (target 90 C hotspot, band 5 C, -1/+1 level, floor 5, emergency 105 C -> level 4). Registry: Mode 0 fixed / 1 auto / 2 performance, Min/MaxLevel0/1, Headroom, ThermalC10... Out Cur/MHz/Util/Throttle/PeakThrottle.
  Measured (dependent-chain timing, 876 ms = 2.7456 GHz): small cores 3.52 GHz (idx 15 = 3532.8) incl. all-core; prime idx 15 = 4473.6 reached on ONE core (538 ms = 4.47 GHz); with both prime cores busy CPUCP holds 4.09 GHz (idx 13) regardless of request = firmware boost limit (core7 alone also 4.09: core6 always has some OS work). Idle: 384 MHz / 1017.6 MHz, SoC idle 48-56 C (was 58-60 at fixed 2.75). All-core sustained: hotspot 70->100 C in ~3 s at full clocks; controller settles at ~2.9 GHz small / 3.84 GHz prime @ ~89 C with fan. Reboot: auto-start OK, 0 SCMI errors. Tools: tools/win/phone/clkstat.ps1, clkload.ps1, clkmeas.ps1. Not done: deep idle (PSCI CPU_SUSPEND via PEP) - Windows still only WFI.
- 2026-12-05 nxclk thermal: default = NO Windows-side throttling (user wants Qualcomm firmware to do it); Eco=1 re-enables the 90 C step controller; HotC10 1150 last-resort failsafe. Verified firmware-only: L15 requested throughout, hotspot pinned ~103 C by CPUCP/LMh, real clocks trimmed 3.51->3.32 GHz (small) / 4.09->3.66 GHz (prime) over 100 s all-core.
- 2026-12-05 RAM 10889 -> 11404 MiB (overlay 17, boot_a ac7d8c93, previous 29f1e55a in out/boot_a-combined-requefi-29f1.img.bak): Windows-vs-Android gap analysis (Physical Memory resource map vs live/memblock.txt) -> qdss_apps 32M, PIL tails 0x89E00000+28M / 0xA2880000+12.5M, Display_Demura (NP05J-only) 44.5M, trust_ui_vm+oem_vm 144M -> Conv; combined-layout boot image 0xA8000000+256M -> BsData (Windows reclaims after boot); 0x880000000+2M (Android NOMAP) now reserved. Kept: Display_Reserved (scan-out), RamConsole, PIL 0x8BA00000-0xA2880000 (ADSP). Rest of 12 GiB = hyp/TZ/firmware (Android also excludes). memtest.ps1 7.9 GB x2 passes 0 errors, 0 WHEA.
- 2026-12-05 CPU DEEP IDLE (ACPI _LPI): before, Kernel-Processor-Power 55 said "Idle state type: None" (WFI only). DT idle-states (all retention type, CPU_SUSPEND returns, no context loss): core ret psci 0x4 (exit ~130 us), cluster ret-pll-off 0x1000054, system apps-pc 0x200C354. Windows' native ACPI LPI with FFH entry = PSCI power_state WORKS (no PEP needed): now "ACPI Idle (LPI) States (2)", ~97 % C2 residency.
  PSCI probe driver drivers/nxpsci (PSCI 1.1; FEATURES(CPU_SUSPEND)=3 = OSI capable + extended StateID): core 0x4 -> 0 (slept ~640 us); cluster/system from a non-last core -> DENIED; SET_SUSPEND_MODE(PC) DENIED even with all cores held awake in an IPI -> Gunyah only allows OS-initiated mode. Windows' container coordination is used as-is (containers SYSM > CL0 cpu0-5 / CL1 cpu6-7). SMEM sleep stats (drivers/nxstats, item 631 apss): count 0 -> APPS_PC never entered (Linux flushes RPMh RSC sleep/wake votes before it; Windows doesn't) - cluster CL5 has no counter.
  Testing via test-signing DSDT override: asl.exe /loadtable (needs 'Action' value too; tools/win/phone/acpiov.ps1 -Remove undoes). Power (charger in same state, batt+USB): core-only 1.92 W, full hierarchy 1.83 / 1.79 W; earlier 2.65 W WFI-only baseline was all-USB (charger losses) -> not strictly comparable; clean unplugged A/B still to do.
  Baked into UEFI: overlay 18 + tools/patches/lpi_asl.py (NX789J_LPI=full|core|off), DSDT.aml rebuilt by iasl; boot_a 3b26b2c8 (prev ac7d8c93 .bak). Override removed; burst test + 16 boots: 0 WHEA / 0 Kernel-Power 41 / 0 bugchecks.
- 2026-12-05 ~02:30-02:45 UI round (Gemini, ui/BRIEF.md; Antigravity stays on Orchestrator). PART B DONE: ui/power/nxbatt 0.3.0.0
  (BATTERY_MINIPORT_INFO_V1_1 + Fdo, BatteryClassSystemControl/WMI, granularity/date/serial, real notify thresholds, 3 s poll)
  -> WinRT AggregateBattery now Idle 23405/23405 mWh (was NotPresent), root\wmi BatteryStatus/StaticData/FullCharged/Runtime OK.
  Arm=2 (persistent). ui/power/nxclk: follows Windows power mode (overlay 961cc777 eco -> EffEco 1, max 10/9; balanced; ded574b5-45a0
  best performance -> auto with min 8/6, headroom 160 (I changed it from Mode 2 = pinned max; Gemini's perf GUID was wrong, fixed);
  outputs PowerMode/OverlayClass/EffEco (Gemini wrote Eco back = clobbered input; renamed). Deployed, start=auto.
  PART A (ui/wifi): nxwifi (WiFiCx 1.0/NetAdapterCx 2.1, root\nxwifi) + nxpeach 0.21 mode 11 (OS 4-way handshake over
  \Callback\NxPeachWlan). I added boot-loop guards: nxwifi Parameters\Arm (0 refuse, 1 once, 2 persistent), nxpeach WlanArm (mode 11
  falls back to 10 unless 1/2). Phone scripts ui/wifi/phone (wlanguard boot task installed = re-arms mode 10 + reboots if no net on a
  trial boot flagged by C:\peach-stage1\wlan11.test; wlanprofile.ps1 builds a profile from SOFTWARE\nxpeach without printing).
  02:42 'devcon install nxwifi.inf root\nxwifi' (mode 10 still active, nxwifi Arm=1) -> phone went OFFLINE (no ping, no USB dump mode)
  = likely bugcheck/hang in nxwifi load/WiFiCx init. Next boot: nxwifi refuses (Arm consumed). TODO: read the minidump/WHEA after
  recovery (C:\Windows\Minidump), fix nxwifi, retry. nxpeach 0.21 NOT installed yet (package in C:\peach-stage1\package21).
- 2026-12-05 ~07:40-08:10 WiFiCx bring-up. The 02:42 hang = BUGCODE_NETADAPTER_DRIVER 0x19E (p1 0x2C; shipped enum = public+1 ->
  InvalidQueueHandle): Gemini's shared queue Cancel called NetTxQueueGetRingCollection on the RX queue (minidump triage parsed by
  hand: stack nxwifi+0x13d4 -> netadaptercx on ExecutionContext thread). Fixed nxwifi 0.1.1: separate Tx/Rx cancel, RX takes
  fragments from the fragment ring (driver sets FragmentIndex), RX notify only when armed, RxQueue cleared on destroy. Loads OK:
  "Wi-Fi" Native 802.11 adapter, WlanSvc auto+running, netsh sees it (g/n, Open + WPA2-PSK CCMP, 2.4 GHz). nxwifi Arm=2.
  nxpeach 0.21.1: Gemini diverted ALL WMI events/frames to the Wlan module as soon as it existed -> startup scan never saw its
  scan-complete -> no handoff; now gated by WlanActive (set right before PeachWlanRun). Mode 11 now: bound, WlanSvc scans arrive
  (WlanScans 5, BssFound 1-6), but no network list visible via netsh (location consent 'Access is denied' even as SYSTEM, even with
  location registry Allow) and no auto-connect yet (profile added via wlanprofile.ps1). PITFALL: pnputil /delete-driver nxpeach
  WIPES Services\nxpeach\Parameters -> restore with ui/wifi/phone/peachparams.ps1 -Mode N [-WlanArm N] (also arms ESP + adsp).
  nxpeach ImagePath now \SystemRoot\System32\drivers\nxpeach.sys (DriverStore copy is TrustedInstaller-only; the .old there).
  Phone has USB RNDIS tether "Ethernet 5" (SSH survives Wi-Fi tests). Guard task nx-wlan-guard installed and working.
- 2026-12-05 ~08:20-09:30 WiFiCx CONNECT WORKS. Root cause of "checking network requirements": the INF is NdisMediumNative802_11,
  so NetAdapterCx frames are Native 802.11 (24-byte data header + LLC/SNAP, no QoS/FCS), but nxwifi passed nxpeach's Ethernet II
  frames straight through -> the OS never parsed M1. nxwifi 0.1.4 converts both ways (RX: FromDS hdr A1=DA A2=BSSID A3=SA + SNAP;
  TX: strip hdr/SNAP -> Eth). Result (after devcon update): 4-way handshake by the OS, 2 keys, DHCP, "Internet" on Wi-Fi,
  ~42 Mbit/s curl bound to the Wi-Fi IP, link 72 Mbps. Also AssocResult BandID now from the frequency.
  Reboot problems found after that: (1) nxwifi creates its adapter before nxpeach's PeachUp, so the adapter kept the 02:4E:58:37:38:39
  placeholder while the vdev used the firmware READY MAC -> PTK/addressing mismatch; (2) the firmware READY MAC is RANDOM per boot
  (nothing provisioned). Fix: both use the fixed SOFTWARE\nxpeach StaMac (same value link mode/nxwlan already uses): nxpeach 0.21.2
  PeachWlanRun loads it (WlanMacFromRegistry=1), nxwifi 0.1.6 reads it at DeviceAdd (MacFromReg=1). DON'T use WdfDeviceSetFailed
  AttemptRestart on a root-enumerated nxwifi: it ends in CM_PROB_FAILED_POST_START (tried in 0.1.5, removed).
  (3) after 21 failed boot connects WlanSvc stopped auto-connecting; deleting + re-adding the profile (wlanprofile.ps1) unblocked it.
  Persistence: autoarm.ps1 now accepts "Wi-Fi" or "NX Wi-Fi" Up and arms ImsiMode 11 + WlanArm 2 (C:\peach-stage1\mode10.force keeps
  mode 10); old script kept as autoarm.ps1.mode10. nxwlan devnode ROOT\NET\0000 disabled. nxpeach runs from
  System32\drivers\nxpeach21N.sys (a running .sys is locked; stage under a new name + ImagePath, then reboot).
  PITFALL: ssh 'powershell -Command & script.ps1' fails on execution policy; always pass -ExecutionPolicy Bypass.
  09:20-09:40 last two pieces: (a) nxwifi starts before SMSS loads the SOFTWARE hive, so it could not read SOFTWARE\nxpeach StaMac at
  boot (fell back to the placeholder -> 69 failed boot connects, M1 never answered). nxwifi 0.1.7 reads its own SYSTEM-hive copy
  Services\nxwifi\Parameters\PeachMac first (written from PeachUp = StaMac), SOFTWARE second. (b) after a failed run WlanSvc stops
  auto-connecting and netsh connect is blocked by the location gate; the native WlanConnect API is NOT gated -> new boot task
  nx-wifi-keep (ui/wifi/phone/wifikeep.ps1 + _install) calls WlanConnect every ~40 s while "Wi-Fi" is not Up.
  VERIFIED reboot: Wi-Fi Up at uptime 33 s, IPv4 Internet, autoarm "link up via Wi-Fi, armed mode 11 next boot". Throughput
  ~42-51 Mbit/s (curl bound to the Wi-Fi IP), link 72 Mbps (HT20 2.4 GHz). Deployed: nxwifi 0.1.7.0 (DriverStore), nxpeach 0.21.3.0
  (System32\drivers\nxpeach213.sys; logs WlanTargetSeen/Rssi/Freq per scan, never the SSID). Not yet tested: a run with no USB tether.
- 2026-12-05 ~09:55 nxbatt 0.3.2: (1) taskbar battery icon missing after boot = the battery comes online after Explorer starts
  and the tray never re-checks (late BatteryClassInitializeDevice hot-add alone did NOT help; Explorer restart or a real
  replug did). Fix: register the battery class from the worker once ADSP data is valid, then fake ONE AC-offline round
  (Flip) -> tray rebuilds its icon. Verified after a cold boot (icon + % without touching Explorer). (2) "charging" on the
  RNDIS tether was the charger's status while the pack net-discharges (~-0.5 A at 0.35-0.4 A USB input): status 1 with
  BattCurrNow < -30 mA is now reported as plugged-in-not-charging. (3) Settings % (11) vs taskbar (13): Settings uses
  Designed capacity; DesignedCapacity now = learned full (P[17]) so both match the fuel-gauge SOC.
- 2026-12-05 ~09:58 nxbatt 0.3.3: after unplugging the cable mid-session the ADSP kept USB online=1 (VBUS 9 mV, I 0) -> Windows
  showed plugged in/charging. Online now requires UsbVoltNow >= 3.5 V (and status "charging" is dropped when offline).
  Verified cable-free: rebooted with nothing plugged in, SSH came back over Wi-Fi only (Wi-Fi Up at 45 s), battery reports
  offline + discharging (-0.22 A), 5%.
- 2026-12-05 ~10:05 nxbatt 0.3.4: plug/unplug latency was ~5-6 s (20 props x fixed 100 ms post-wait + 3 s sleep). Now Ask()
  waits for the actual reply, a fast path polls USB online+VBUS every ~0.5 s and publishes immediately on a change
  (FastPublish counter), full sweep every ~5 s. Verified on the 60 W charger: 16.3 V, charging, ~38 GLINK requests / 5 s.
- 2026-12-05 ~10:30 BATTERY LIFE round 1: powercfg /energy showed a permanent kernel 1 ms timer request = nxpeach mode 11 run
  loop (ExSetTimerResolution(10000) + 1 ms poll on Bhi.Event) -> defeats the _LPI deep idle. nxpeach 0.21.4: adaptive poll
  (fast 1 ms only while data frames/TX flow, 100 ms hold; slow = default tick, wait on Bhi.Event which TX/commands/MSI DPC
  signal; slow->fast needs >= 4 data/TX frames per tick or a TX backlog; scan/connect/keys force fast). Firmware sends
  ~10 WMI events/s (id 0x7001) - NOT counted as activity. Counters WlanHiRes/WlanIdleEntries/WlanAct*; live A/B switch
  Parameters\WlanForceFast=1 (re-read every 5 s). Result: no outstanding kernel timer request, download ~41-47 Mbit/s,
  gateway ping 14.6 ms avg (was ~2 ms; sparse traffic waits one tick). Runs as System32\drivers\nxpeach216.sys.
- 2026-12-05 BATTERY LIFE round 2 (Wi-Fi STA power save): nxpeach 0.21.5 (nxpeach217.sys) adds live reg knob
  Services\nxpeach\Parameters WlanPowerSave (applied every 5 s via WMI 0x6c, WlanPsActive reports it). Unplugged A/B
  (on/off/on/off, 75 s each, no traffic): PS on 1.46/1.30 W, PS off 1.33/1.28 W median -> NO saving (Wi-Fi idle is not
  the consumer; the first test was biased by safety pings in the PS-on phase only). Default stays 0. Idle on battery,
  screen on, Wi-Fi associated: ~1.3 W. Remaining suspects: display panel/backlight (no DSI control under GOP), CPU
  power collapse, nxclk 40 ms tick. Scheduled tasks on battery need -AllowStartIfOnBatteries.
- 2026-12-06 CRASH RECOVERY: CrashControl AutoReboot was 0 -> every bugcheck parked on the BSOD (dumps were written). Now
  AutoReboot 1, CrashDumpEnabled 3, bcd recoveryenabled No + bootstatuspolicy IgnoreAllFailures (no WinRE parking without touch).
  drivers/nxwdt (system start, tools/win/phone/crashsetup.ps1): bugcheck callback -> 3 s -> PSCI SYSTEM_RESET (fallback RESET2);
  Gunyah virt wdt armed (bite 60 s, pet every 15 s only while a DelayedWorkQueue item completes). Test hooks Parameters
  TestCrash=1 / TestHang=1 (flushed one-shots). VERIFIED: TestCrash -> bugcheck 0xE2 (0x4E58), minidump written, rebooted alone.
  TestHang (bite -> dump mode -> PC tools/win/dumpwatch.ps1 Sahara reset) NOT yet tested.
  The boot after the crash test had no Wi-Fi: IPCR ch20 START timeout (the known intermittent bug) -> nxpeach 0.21.6
  (nxpeach218.sys) retries up to 2x with SoC global reset + BHI + transport (MhiIpcrRetry*). And autoarm used to skip re-arming
  pcie/v2m/ADSP after any no-link boot (= Wi-Fi AND battery gone until manual re-arm); now re-arms up to 3 failed-link boots in
  a row (C:\peach-stage1\autoarm.fails). LAN SSH: firewall rule nx-ssh-lan (LocalSubnet); PC ssh aliases nx (LAN) / nxts (Tailscale).
  NEXT (user ask): phone reachable from the PC over USB while Windows runs = USB device mode (UFX/URS role switch + net function).
- 2026-12-06 ~02:15 *** USB LINK TO THE PC WHILE WINDOWS RUNS *** (`ssh nxusb` = 127.0.0.1:2222 on the PC -> phone sshd, ~20 MB/s, USB2 HS).
  Pieces: (1) DSDT override live/dsdt_urspld.aml (URSE=1 + \_SB.UCSI NXUC0001/CON0 + _PLD on URS0; asl.exe /loadtable, Action 0).
  (2) nxbatt 0.4.0 bridges UCSI over pmic_glink (owner 0x800B) via \Callback\NxUcsi (ui/usbc/nxucsi_if.h).
  (3) ui/usbc/nxucm.c (0.1.4, UcmCx client, replaces nxucsi on ACPI\NXUC0001): PPM reset + notifications + GET_CONNECTOR_STATUS,
      UcmConnectorTypeCAttach/Detach; Parameters Attached/Partner(2=DFP=PC)/StatusRaw; QSCRATCH VBUS override (was already set;
      QscrPending crash guard); debug PeekAddr/PeekLen->PeekData, PokeAddr/Mask/Val (USB windows only).
      UcmCx->URS role events do NOT reach URS here (tried RoleSwitchMode 0,3,4,5,6, _PLD match) -> role is driven via
      Enum\ACPI\QCOM0C8B\0\Device Parameters RoleSwitchMode: 1 = host (xHCI child), 2 = function (UFX child) + device restart.
  (4) tools/win/phone/usbfncfg.ps1: USBFN 1209:8751 bcd 0x0101, GenericUsbFn bulk 0x81/0x01, MS OS compat WINUSB + DeviceInterfaceGUID
      {8E2A61F3-...}. ufx01000 gotchas: USBFN\Default AND Configurations\Default keys must exist, NO InterfaceNumber value.
      UFX only sets DCTL.RunStop after a class driver sends IOCTL_GENERICUSBFN_ACTIVATE_USB_BUS; without it it times out as
      "invalid DCP". Restarting the controller while a handle is open -> "pending reboot" (nxlink now closes on query-remove).
  (5) tools/nxlink/phone/nxlink.cs = service nxlink (csc on the phone, install.ps1): role loop (Attached&&Partner==2 -> mode 2,
      else 1, 2 s debounce, pnputil restart) + GenericUsbFn <-> TCP mux (frame type/chan/len16; HELLO/OPEN port/DATA/CLOSE).
      Log C:\peach-stage1\nxlink.log. PC: tools/nxlink/pc/nxlinkpc.exe (WinUSB, no admin/driver; Startup shortcut, log
      %LOCALAPPDATA%\nxlinkpc.log; args local:remote, default 2222:22). ssh alias nxusb (HostKeyAlias nx-phone).
  NOT yet verified: unplug -> back to host mode (hub/tether) automatically; SS (only HS links; DSTS SS.Disabled).
- 2026-12-06 Round UI-2 (touch) handed to Gemini/Antigravity: ui/touch/BRIEF.md (GT9916 on GENI SPI 0xA90000, reset gpio161,
  irq gpio162, L4 1.8 V / L14 3.2 V). Results go to ui/touch/RESULTS.md; 30-min check-in watcher in the Claude session.
- 2026-12-06 02:15 VERIFIED watchdog hang recovery: nxwdt TestHang=1 -> no pets -> Gunyah bite (~30 s after arming) -> ZTE dump mode
  19D2:0112 -> PC tools/win/dumpwatch.ps1 (usbipd attach + sahara RESET) -> Windows back on its own (~3.5 min total), Wi-Fi and the
  USB link (nxlinkpc reconnects by itself) restored. Needs the PC + cable + dumpwatch running; without them a hang still needs a forced restart.
- 2026-12-06 07:50-09:16 *** TOUCH: GT9916 TALKS OVER SPI, Windows has an HID touch screen *** (ui/touch/nxtouch 0.15.0.0 by Gemini,
  tested by Claude, results ui/touch/RESULTS.md). SE4 is GSI-only (FIFO_IF_DISABLE=1) -> GPI DMA (gpi_dma1 GPII 1, polling).
  apps_smmu: USFCFG=1 (unmatched SID -> silent hard reset); hyp turns S2CR bypass into fault -> claim free SMRs 5/6 for SID 0xB6
  (gpi) + 0xA3 (QUP1 SE wrapper) with S2CR=0x1 (CB1, UEFI's S1-off identity CB). + RPMh BCM votes (QUP1/CN1/SN2/SN0/SH0/MC0/CN0/
  SH1/ACV) + LDO votes ldob4/ldob14. FW "BERLIN"/9916, IC info OK, touch-data 0x10308. Mode 3/4 = touch via VHF (edge polling of
  gpio162, ~3 idle INT pulses/s, empty). OPEN: physical touch test (owner), display off/on test, HW IRQ via TLMM summary GSIV 0xF0
  (not installed - storm risk), Arm 2 (persistent) guard untested -> still one-shot Arm 1 (touch is off after a reboot).
- 2026-12-06 ~09:40 Wi-Fi 5 GHz re-look: all WLAN rails incl. ant-share L6K 1800 mV are voted by UsbHost PcieSeq.h (rail theory out); DT
  has no FEM/antenna GPIOs (FEM via chip RFFE). Old fw log m17/g6.dec: "phyrf_reset_IsChannelSwitchFCS: Scan FCS failed, phyId=1,
  doScanCalFcsFlag=1, reloadIni=0" (phy 1 = 5 GHz side; phyId=0 had reloadIni=1) + WMAC1_DIS:1 + coex UwbSystemUpdateResult(10).
  Lead: the 5 GHz phy never gets its INI/cal loaded for scan channel switches -> deaf. Next: find what makes reloadIni=1 for phy 1
  (BDF/cal/INI download per phy, WMI_PDEV_SET_HW_MODE / per-pdev init on the 2nd pdev) vs Android's WMI sequence.
- 2026-12-06 10:10 touch on ACPI: live/dsdt_touch.aml (= dsdt_urspld + \_SB.NXTS NXTS0001, Interrupt 0xF0 shared only) loaded via
  asl /loadtable; root\nxtouch removed; ACPI\NXTS0001 binds nxtouch, Mode 4 runs from boot (Arm 1 one-shot, consumed). HW IRQ
  connected but ISR never fires (TLMM routing, done-22 with Gemini); edge polling still works. Rollback: re-load dsdt_urspld.aml.
- 2026-12-06 10:50 owner tests: (1) TOUCH: no events at all while touching; INT ~240/s constant = THP firmware streams raw frames
  (FrameDataAddr 0x10400), TouchDataAddr 0x10308 always empty -> need coordinate-mode command or host-side frame processing
  (done-24 with Gemini). (2) USB-PD hub (05E3:0610 USB2 hub + 05E3:0626 SS hub + RTL8153): phone gets 9 V PD and charges, host
  role OK (RoleSwitchMode 1, nxucm Partner 4), SS path works (Ethernet), but USB2 devices on it -> "Device Descriptor Request
  Failed" (VID_0000&PID_0002), mouse 1532:008C enumerated once at 08:35 phone time. Suspect eUSB2 repeater/HS signal path with
  this hub. (3) Power/volume buttons do nothing in Windows (ACPI0011 HID button device in Error).
- 2026-12-06 10:55 PD hub follow-up: not nxlink (no role change), not hot-plug/PD (mouse pre-plugged, cold replug: the hub's own USB2
  hub 05E3:0610 now fails "Device Descriptor Request Failed" on root port 1, SS hub 0626 OK). => HS/USB2 signal path phone<->hub
  unreliable in host mode (eUSB2 repeater tuning? host-mode HS PHY settings), SS fine. Next: orientation flip test, then compare
  eUSB2 repeater (PMIC/I2C repeater on SM8750, DT "eusb2-repeater" tuning params) vs what UEFI programs.
  Flip test (plug rotated): SS hub 0626 GONE (SS lanes fixed to one orientation - no Type-C lane mux/orientation switch under
  Windows), USB2 hub 0610 now enumerates but flaps every ~5 s (descriptor failures on root port 1). => HS marginal in BOTH
  orientations (signal quality/eUSB2 repeater host-mode tuning), SS only in the original orientation. Owner flips back for Ethernet.

## 2026-12-06 17:20 - NATIVE TOUCHSCREEN WORKS (nxtouch 0.31.0.0, ui/touch)
- GT9916 runs THP firmware: raw 240 Hz frames, no coordinate mode (Android = zte_tpd.ko forwarder + libgdix_tsa.so userspace).
- Key: frames are scrambled per 64-B block (XOR 0x5A5A5A5A + 16-dword permutation, from libgdix_tsa gdix_decrypt);
  18x40 grid at frame byte 20; finger lowers raw ~1000; noise +-35.
- Host-side detector: baseline + spatial/temporal tests + 5x5 centroid + adaptive smoothing + 20 px deadband + track rescue,
  valley-aware NMS (2 fingers), palm rejection. Report native portrait coords (AxisFlags 0); Windows rotates for landscape.
- Arm 2 persistent (Arm2FailCount failsafe). Verified: boot, reboot, display off/on resume, multi-touch, palm.
- Stock Android THP libs pulled read-only from vendor_a (super on PhysicalDrive0 LBA 8968) -> ui/touch/ref.
- 2026-12-06 ~15:20 Keys + PD hub follow-up: power/volume keys WORK (ui/keys/nxkeys, read-only SPMI observer, VHF; see
  ui/keys/RESULTS.md). PD hub USB2: eUSB2 repeater (PMIH010x SID7 0xFD00) holds the stock DT override (0x51=0x0A, 0x57=0x03,
  EN 0x46=0x80) -> repeater tuning NOT the cause; DWC3 GUSB2PHYCFG=0x00102400 (SUSPHY/ENBLSLPM already 0), GCTL host.
  After the 5 GHz reboots the PD hub + mouse 1532:008C + RTL8153 Ethernet work, USB2 hub 0610 stable over 40 s of polling
  (SS hub 0626 absent this time, so Ethernet runs over USB2 -> probably the other plug orientation). Earlier flapping not reproduced.
  Remaining USB gap = SS only in one orientation (no Type-C lane mux/orientation switch under Windows).
- 2026-12-06 ~18:00 PAUSED by owner. State: phone at Windows desktop with ADSP + Wi-Fi dead (boot 17:42, nxbatt 0.4.1.0,
  nxpeach 0.22.1.0 all W5 switches 0). 5 GHz: ui/wifi5g RESULTS.md (6 safe runs, all 0 frames; Flags2 6/7 kills WMI READY);
  Gemini done-7 = nxpeach 0.22.2.0 (W5BdfElf/W5HdsBin/W5SoftSku/W5ChainMask5g) built+signed in ui/usbc/package/nxpeach, NOT
  installed/tested. Battery abandon bug: C:\zte\backup\BUGS.md. Keys DONE (ui/keys). PD hub USB2 OK.
- 2026-12-06 ~20:30 RECOVERED. Root cause of the evening's Wi-Fi/ADSP/hub deaths: nxpeach 0.22.x saved cfg->Flags2 into its own
  switch W5InitFlags2 -> self-arming WMI READY hang every 2nd boot (W5InitVdevs was also left 1). Hive patched offline from Android
  (ntfs-3g rw, 3 bytes, original live/hive/SYSTEM.orig-20261206), nxpeach 0.22.2.1 (W5InitFlags2Value) live via ImagePath
  \SystemRoot\System32\drivers\nxpeach.sys; 2 clean reboots. Touch: vGIC stopped delivering SPI 240 once -> nxtouch 0.31.1.0
  status-polling fallback (works). Testers: zero ALL W5 switches (w5off.ps1 was incomplete).
- 2026-12-06 ~20:30 ADSP DECOUPLED FROM WI-FI: ESP \EFI\nx\adsp (persistent; UsbHost AdspUp() already honoured it, runs BEFORE
  PcieUp) set; autoarm.ps1 now re-asserts adsp + adsp-once FIRST, before the 4-min Wi-Fi wait and the 3-fail cutoff (old copy
  autoarm.ps1.pre-adsp). Root of "ADSP gone after a bad Wi-Fi boot": adsp-once was only re-armed by autoarm after the Wi-Fi wait.
  VERIFIED: boot with BhiArm 0, no pcie/v2m/adsp-once -> battmgr up, 92 %, charging. Undo: delete S:\EFI\nx\adsp (or from Android, ESP sda13).

## 2026-12-07 .. 12-11 summary (public log; details in ui/*/RESULTS.md and docs/KNOWN-ISSUES.md)
- 2026-12-08 Bluetooth (ui/bt/nxbt): BthMini PnP deadlock fixed (non-power-managed child queues), BT_EN cycle + GENI
  M-cancel at each driver start (chip no longer goes mute after a restart), **3.2 Mbaud** via the peripheral-core 0x31 baud
  packet (HCI 0xFC48 is ignored on this chip). nxbt 0.1.39: A2DP 267-412 kbit/s, 0 drops. SCO (hands-free) still silent.
- 2026-12-08 idle heat: nxtouch busy-polled after the touch HW IRQ stalled -> nxtouch 0.32.2 (50 Hz idle scan, no 1 ms
  timer, sleep during GPI DMA): idle CPU 12 % -> 2.4 %, SoC 54 -> 47 C. CPU DVFS verified working (drivers/nxcpuf SCMI
  probe). The remaining prime-core boost was an interrupt storm on core 6.
- 2026-12-09 root cause of both: Windows interrupt steering under Gunyah left the TLMM summary SPI stuck pending in the
  virtual GIC. Fix: INF `Interrupt Management\Affinity Policy` DevicePolicy 4 (one CPU) -> nxtouch 0.32.3; the USB
  controller IRQs are pinned the same way.
- 2026-12-09 USB link drops (phone sees a reset the PC never sent): nxlinkpc probes GET_CONFIGURATION and cycles the hub
  port on a STALL (needs elevation); ui/usbreset analysis (LPM already off; remaining Android diff = GUSB2PHYCFG.SUSPHY),
  nxusbq filter built, not installed.
- 2026-12-09 ui/wifips: STA power-save parameter set (nxpeach 0.22.0.0 branch) built, not deployed (no measurable saving
  at screen-on idle in the earlier A/B).
- 2026-12-09/10 Modern Standby: phone never wakes after a few minutes of screen-off, also unplugged (test 3) ->
  phone-side. Theory: deepest idle under Gunyah + no wake timer; nxkeys polls the power button on a timer (no IRQ).
  Workaround: standby disabled. Open.
- 2026-12-11 PARKED. Phone back on Android, WoA boot chain + partitions kept. Public docs, release packages and this
  summary published 2026-12-12.
