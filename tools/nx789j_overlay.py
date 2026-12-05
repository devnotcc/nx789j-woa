#!/usr/bin/env python3
"""Turn a staged NP05J Mu-Silicium workspace into an NX789J (RedMagic 10 Pro) build.

Run AFTER build_np05j_hybrid.sh step [3/7] has staged np05jPkg + NP05J DXEs, and BEFORE patching/building.
  python3 nx789j_overlay.py <WS> <woa-redmagic dir>

What it does (all in the disposable workspace, upstream/ untouched):
  1. Replace every NP05J DXE/.depex in Binaries/nubia_np05j with the NX789J stock one (from our uefi_a).
  2. Patch them with NP05J's patch list; every patch asserts the original bytes at the offset before writing.
     The whole-file SHA pin is replaced by our own file hash; QcomChargerDxeLA offsets are relocated (-0x104,
     located by masked-instruction pattern match, unique hit per site).
  3. Panel XML -> ours; touch DXE (NP05J Synaptics TCM2) removed; geometry/SMBIOS PCDs -> NX789J;
     MemoryMapLib high-DDR hyp gaps -> ours.
  4. Board DTB -> our live DTB with /chosen snapshot properties stripped (done by the shell script with fdtput).
"""
import hashlib, re, shutil, struct, sys
from pathlib import Path

WS = Path(sys.argv[1]); WR = Path(sys.argv[2])
BIN = WS / "Binaries/nubia_np05j"
PKG = WS / "Platforms/ZTE/nubia_np05jPkg"
OURS = WR / "stockfw/uefi_a_dxe"
RAW = WR / "stockfw/rawfiles"

ALIAS = {"PmicDxeLa": "PmicDxe", "SPMIDxe": "SPMI", "TLMMDxe": "DALTLMM", "QupDxe": "Qup", "I2CDxe": "I2C",
         "SPIDxe": "SPI", "HWIODxe": "HWIODxeDriver", "PlatformInfoDxe": "PlatformInfoDxeDriver",
         "ChipInfoDxe": "ChipInfo", "DALSYSDxe": "DALSys", "HALIOMMUDxe": "HALIOMMU",
         "XhciPciEmulationDxe": "XhciPciEmulation", "GLinkDxe": "GlinkDxe"}

def die(msg):
    sys.exit("nx789j_overlay: " + msg)

# ---------- 1. swap DXEs ----------
swapped = 0
for efi in sorted(BIN.rglob("*.efi")):
    if efi.name.endswith(".patched.efi"):
        efi.unlink(); continue          # regenerated below from OUR binaries
    stem = efi.stem
    src = OURS / (ALIAS.get(stem, stem) + ".efi")
    if not src.exists():
        die(f"no NX789J counterpart for {efi.relative_to(BIN)} (looked for {src.name})")
    shutil.copyfile(src, efi)
    dep = efi.with_suffix(".depex"); odep = src.with_suffix(".depex")
    if dep.exists():
        if not odep.exists(): die(f"{dep.name}: NP05J has a depex, ours ({odep.name}) does not")
        shutil.copyfile(odep, dep)
    swapped += 1
print(f"[nx789j] swapped {swapped} DXEs with NX789J stock binaries")

# ---------- 2. patches ----------
ns = {"__name__": "np05j_patches"}
exec(compile((BIN / "build_pakala_patches.py").read_text(), "build_pakala_patches.py", "exec"), ns)
RELOC = {"QcomChargerDxe/QcomChargerDxeLA": -0x104}
drivers = BIN / "QcomPkg/Drivers"
for rel, _np05j_sha, edits in ns["PATCH_SPECS"]:
    src = drivers / f"{rel}.efi"; dst = drivers / f"{rel}.patched.efi"
    data = bytearray(src.read_bytes())
    d = RELOC.get(rel, 0)
    for off, orig, repl in edits:
        o = off + d
        # UFS code cave stays where it is (same binary layout); only charger is relocated
        got = bytes(data[o:o + len(orig)])
        if got != orig:
            die(f"{rel} @ {o:#x}: expected {orig.hex()} got {got.hex()} -- refusing to patch")
        data[o:o + len(repl)] = repl
    cs = ns["update_pe_checksum"](data)
    dst.write_bytes(data)
    print(f"[nx789j] patched {rel} ({len(edits)} edits, reloc {d:+#x}, csum {cs:#010x}, "
          f"src sha {hashlib.sha256(src.read_bytes()).hexdigest()[:12]})")

# ---------- 3. raw files, touch, PCDs, memory map ----------
for f in ("SecParti.cfg", "uefipil.cfg"):
    if (BIN / "RawFiles" / f).read_bytes() != (RAW / f).read_bytes():
        die(f"{f} differs from ours - review before building")
panel_np, panel_us = "Panel_zte_himax_hx8874_9p06_dsc_cmd.xml", "Panel_zte_bf237_rm692h5_6p8_dev0_dsc_cmd.xml"
(BIN / "RawFiles" / panel_np).unlink()
shutil.copyfile(RAW / panel_us, BIN / "RawFiles" / panel_us)

def sub(path, pat, rep, count=1, flags=0):
    s = path.read_text(encoding="utf-8")
    n = len(re.findall(pat, s, flags))
    if n != count: die(f"{path.name}: pattern {pat!r} matched {n}x, expected {count}")
    path.write_text(re.sub(pat, rep, s, flags=flags), encoding="utf-8")

sub(PKG / "Include/RAW.inc", re.escape(panel_np), panel_us, count=2)
# NP05J touch = Synaptics TCM2 on the tablet's bus; do not probe it on a phone
sub(PKG / "nubia_np05j.dsc", r"\n\s*nubia_np05jPkg/Drivers/Np05jTouchDxe/Np05jTouchDxe\.inf", "")
sub(PKG / "Include/DXE.inc", r"\n\s*INF nubia_np05jPkg/Drivers/Np05jTouchDxe/Np05jTouchDxe\.inf", "")
dsc = PKG / "nubia_np05j.dsc"
for pcd, val in [("PcdFrameBufferWidth", "1216"), ("PcdFrameBufferHeight", "2688"),
                 ("PcdSetupVideoHorizontalResolution", "1216"), ("PcdSetupVideoVerticalResolution", "2688")]:
    sub(dsc, rf"({pcd}\|)\d+", rf"\g<1>{val}")
for pcd, val in [("PcdSmbiosSystemModel", "NX789J"), ("PcdSmbiosSystemRetailModel", "REDMAGIC 10 Pro"),
                 ("PcdSmbiosSystemRetailSku", "NX789J"), ("PcdSmbiosSystemBoardModel", "NX789J")]:
    sub(dsc, rf'({pcd}\|)"[^"]*"', rf'\g<1>"{val}"')

mm = PKG / "Library/MemoryMapLib/MemoryMapLib.c"
# Our live /memory node: RAM ..0x8_AF90_0000, 0x8_B000_0000..0x8_B72C_0000, 0x8_C000_0000.. (12 GB SKU)
sub(mm, r'\{"hyp_high_gap1", 0x8AF300000, 0x00D00000,', '{"hyp_high_gap1", 0x8AF900000, 0x00700000,')
sub(mm, r'\{"hyp_high_gap2", 0x8B12C0000, 0x0ED40000,', '{"hyp_high_gap2", 0x8B72C0000, 0x08D40000,')
print("[nx789j] panel xml, touch removed, PCDs 1216x2688 + SMBIOS NX789J, high-DDR gaps set")

# ---------- 4. optional Combined-BOOT layout (route B): FD at 0xA7100000 / 3 MiB like upstream SM8750 dodge ----------
import os
if os.environ.get("NX789J_LAYOUT") == "combined":
    sub(mm, r'\{"FD_Reserved", 0xA7000000, 0x00400000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK\},',
        '{"FD_Reserved", 0xA7000000, 0x00100000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},\n'
        '  {"UEFI_FD", 0xA7100000, 0x00300000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},')
    sub(mm, r'\{"Kernel", 0xA8000000, 0x00010000,[^\n]*\n\s*\{"UEFI_FD", 0xA8010000, 0x00200000,[^\n]*\n\s*\{"Kernel_Reserved", 0xA8210000, 0x0FDF0000,[^\n]*',
        '{"Kernel", 0xA8000000, 0x10000000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, WRITE_BACK_XN},')
    print("[nx789j] combined layout: UEFI_FD 0xA7100000/3MiB, Kernel 0xA8000000/256MiB reserved")

# ---------- 5. boot menu: portrait-responsive layout + NX789J branding (NP05J layout was 2400x1504 landscape) ----------
bm = PKG / "Application/Np05jBootMenuApp/Np05jBootMenu.c"
sub(bm, r'INT32             ColX    = 420;\n    INT32             ColW    = 1560;\n    INT32             StartY  = 314;',
    'BOOLEAN           Portrait = (Ctx.ScreenW < Ctx.ScreenH);\n'
    '    INT32             ColX    = Portrait ? 48 : 420;\n'
    '    INT32             ColW    = Portrait ? ((INT32)Ctx.ScreenW - 96) : 1560;\n'
    '    INT32             StartY  = Portrait ? 460 : 314;\n'
    '    INT32             UtilY   = Portrait ? (StartY + (INT32)STARTUP_COUNT * 122 + 24) : 1074;\n'
    '    INT32             UtilW   = Portrait ? ((ColW - 24) / 2) : 372;\n'
    '    INT32             BanY    = Portrait ? (UtilY + 2 * 100 + 16) : 1192;\n'
    '    INT32             HintY   = Portrait ? (BanY + 90) : 1344;')
sub(bm, r'ItemRect\[STARTUP_COUNT \+ U\] = \(NP05J_RECT\)\{ ColX \+ \(INT32\)U \* \(372 \+ 24\), 1074, 372, 88 \};',
    'ItemRect[STARTUP_COUNT + U] = Portrait\n'
    '        ? (NP05J_RECT){ ColX + (INT32)(U % 2U) * (UtilW + 24), UtilY + (INT32)(U / 2U) * 100, UtilW, 88 }\n'
    '        : (NP05J_RECT){ ColX + (INT32)U * (372 + 24), 1074, 372, 88 };')
sub(bm, r'"SunUEFI / NP05J"', '"REDMAGIC NX789J"')
sub(bm, r'"24GB \| ', '"12GB | ')
sub(bm, r'Np05jUiDrawText5x7 \(&Ctx, ColX, 266, 4U,', 'Np05jUiDrawText5x7 (&Ctx, ColX, StartY - 48, 4U,')
sub(bm, r'NP05J_RECT BanR = \{ ColX, 1192, ColW, 54 \};', 'NP05J_RECT BanR = { ColX, BanY, ColW, 54 };')
sub(bm, r'Np05jUiDrawText5x7 \(\n\s*&Ctx,\n\s*144,\n\s*1344,\n\s*4U,\n\s*COL_SUBTEXT,\n\s*"F12: TIANOCORE SETUP   ESC: BIOS SETUP   TAP ANY OPTION"\n\s*\);',
    'Np05jUiDrawText5x7 (&Ctx, Portrait ? ColX : 144, HintY, Portrait ? 3U : 4U, COL_SUBTEXT,\n'
    '        Portrait ? "F12: TIANOCORE SETUP   ESC: BIOS SETUP" : "F12: TIANOCORE SETUP   ESC: BIOS SETUP   TAP ANY OPTION");')
sub(bm, r'Np05jUiDrawText5x7 \(\n\s*&Ctx,\n\s*144,\n\s*1404,\n\s*3U,',
    'Np05jUiDrawText5x7 (\n        &Ctx,\n        Portrait ? ColX : 144,\n        HintY + 60,\n        3U,')
print("[nx789j] boot menu: portrait layout, NX789J branding, 12GB")

# ---------- 6. boot menu: disable the 5-minute BDS watchdog (EDK2 arms it for every launched boot option) ----------
sub(bm, r'(UefiMain \([^{]*\{[^}]*?)EfiBootManagerConnectAll \(\);',
    r'\1gBS->SetWatchdogTimer (0, 0, 0, NULL);  /* NX789J: menu may sit idle; no 5-min BDS watchdog reset */\n  EfiBootManagerConnectAll ();',
    flags=re.S)
print("[nx789j] boot menu: BDS watchdog disabled while in menu")

# ---------- 7. reset-path instrumentation (menu ANDROID / watchdog reset hangs; USB stays alive) ----------
# Log every reset-notify handler, the PSCI return value, and fall back to PSCI SYSTEM_RESET2 if SYSTEM_RESET returns.
rs = WS / "Mu_Basecore/MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystem.c"
sub(rs, r'(  mResetNotifyDepth\+\+;\n)',
    r'\1  DEBUG ((DEBUG_ERROR, "NX789J ResetSystem: type=%d status=%r depth=%d\\n", ResetType, ResetStatus, mResetNotifyDepth));\n')
sub(rs, r'(\n(\s*)Entry->ResetNotify \(ResetType, ResetStatus, DataSize, ResetData\);)',
    r'\n\2DEBUG ((DEBUG_ERROR, "NX789J ResetSystem: notify %p\\n", Entry->ResetNotify));\1', count=3)
sub(rs, r'(\n  switch \(ResetType\) \{\n    case EfiResetWarm:)',
    r'\n  DEBUG ((DEBUG_ERROR, "NX789J ResetSystem: notifies done, calling platform reset\\n"));\1')
sub(rs, r'(  // Given we should have reset getting here would be bad\n  //\n)  ASSERT \(FALSE\);',
    r'\1  DEBUG ((DEBUG_ERROR, "NX789J ResetSystem: platform reset RETURNED (type %d)\\n", ResetType));')
# Stock UFSDxe's reset notify hangs forever (runs after ClockDxe's notify; seen on device 2026-11-28:
# notify RpmhDxe+0x1554 ok, ClockDxe+0x1cfc ok, UFSDxe+0x3f1c never returns). PSCI reset needs none of them,
# and at runtime (Windows) EDK2 skips them anyway -> skip all boot-time reset notifies.
sub(rs, r'    if \(!EfiAtRuntime \(\)\) \{',
    r'    DEBUG ((DEBUG_ERROR, "NX789J ResetSystem: skipping boot-time reset notifies (UFSDxe notify hangs)\\n"));\n'
    r'    if (!EfiAtRuntime () && FALSE /* NX789J_SKIP_NOTIFY */) {')
ps = WS / "Mu_Basecore/ArmPkg/Library/ArmPsciResetSystemLib/ArmPsciResetSystemLib.c"
sub(ps, r'(  // Send a PSCI 0\.2 SYSTEM_RESET command\n  Args\.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_RESET;\n\n  ArmMonitorCall \(&Args\);\n)',
    r'\1  DEBUG ((DEBUG_ERROR, "NX789J PSCI SYSTEM_RESET returned %lx\\n", (UINT64)Args.Arg0));\n'
    r'  Args.Arg1 = 0; Args.Arg2 = 0; Args.Arg3 = 0;\n'
    r'  Args.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_RESET2_AARCH64;  /* type 0 = SYSTEM_WARM_RESET per PSCI 1.1 */\n'
    r'  ArmMonitorCall (&Args);\n'
    r'  DEBUG ((DEBUG_ERROR, "NX789J PSCI SYSTEM_RESET2 returned %lx\\n", (UINT64)Args.Arg0));\n', count=1)
rl = PKG / "Library/Np05jResetLib/Np05jResetLib.c"
sub(rl, r'(\n  gRT->ResetSystem \(ResetType, EFI_SUCCESS, 0, NULL\);)',
    r'\n  DEBUG ((DEBUG_ERROR, "NX789J Np05jExecuteReset: target=%d type=%d gRT->ResetSystem=%p\\n", Target, ResetType, gRT->ResetSystem));\1')
print("[nx789j] reset path instrumented (+SYSTEM_RESET2 fallback)")

# ---------- 8. Win11 ARM preset must not enable NP05J's tablet touch (Synaptics on SPI4 does not exist on NX789J) ----------
bc = PKG / "Library/Np05jBiosConfigLib/Np05jBiosConfigLib.c"
sub(bc, r'(Config->AcpiTableProfile    = NP05J_ACPI_PROFILE_MINIMAL;(?:(?!Np05jPreset).)*?Config->AcpiTouchEnable     = )1;',
    r'\g<1>0;  /* NX789J: no SPI4 touch */', flags=re.S)
sub(bc, r'(Config->AcpiPcieEnable      = 1;\n\s*Config->AcpiTouchEnable     = )1;', r'\g<1>0;  /* NX789J: no SPI4 touch */')
print("[nx789j] BIOS presets: ACPI touch stays off")

# ---------- 9. debug access: map Android's ramoops (RamConsole) so the UEFI shell can dmem it ----------
# HobOnlyNoCacheSetting = resource HOB but no MMU mapping -> 'dmem E4A00000' faulted (ASSERT ArmCpuDxe) on 2026-11-28.
# AddMem + MEM_RES/Reserv = mapped uncached, never allocated, reported Reserved to the OS (same as XBL_Ramdump).
mml = PKG / "Library/MemoryMapLib/MemoryMapLib.c"
sub(mml, r'\{"RamConsole", 0xE4A00000, 0x00200000, HobOnlyNoCacheSetting,', '{"RamConsole", 0xE4A00000, 0x00200000, AddMem,')
print("[nx789j] RamConsole (Android ramoops) mapped for UEFI-shell inspection")

# ---------- 10. picker 'UEFI' must open the menu, not auto-launch Windows (keeps shell/BIOS/fastboot reachable) ----------
sub(bm, r'\} else if \(Rec->Target == NP05J_BOOT_TARGET_WINDOWS\) \{\n\s*Np05jLaunchWindowsArm \(Ctx\);',
    '} else if (Rec->Target == NP05J_BOOT_TARGET_WINDOWS) {\n      /* NX789J: stay in the menu; WINDOWS 11 ARM tile launches it */')
print("[nx789j] picker handoff: menu instead of auto-launching Windows")

# ---------- 11. debug app: tools/fbtest (direct framebuffer writes before/after ExitBootServices) ----------
shutil.copytree(WR / "tools/fbtest", PKG / "Application/Nx789jFbTest", dirs_exist_ok=True)
sub(PKG / "nubia_np05j.dsc", r"(\n\s*nubia_np05jPkg/Application/Np05jBootMenuApp/Np05jBootMenuApp\.inf)",
    r"\1\n  nubia_np05jPkg/Application/Nx789jFbTest/FbTest.inf")
print("[nx789j] FbTest.efi debug app added")

# ---------- 12. UEFI fastboot may write our Windows partitions (esp, win) besides sunuefi_esp/sunuefi_root ----------
fs = PKG / "Drivers/Np05jUsbSerialDxe/Np05jFastbootStorage.c"
sub(fs, r'\(AsciiStrCmp \(Name, "sunuefi_root"\) == 0\)\)',
    '(AsciiStrCmp (Name, "sunuefi_root") == 0) ||\n                        (AsciiStrCmp (Name, "esp") == 0) || (AsciiStrCmp (Name, "win") == 0))')
print("[nx789j] UEFI fastboot: esp + win writable")

# ---------- 13. debug app: tools/wdtarm (arm Gunyah virtual watchdog before an OS launch) ----------
shutil.copytree(WR / "tools/wdtarm", PKG / "Application/Nx789jWdtArm", dirs_exist_ok=True)
sub(PKG / "nubia_np05j.dsc", r"(\n\s*nubia_np05jPkg/Application/Nx789jFbTest/FbTest\.inf)",
    r"\1\n  nubia_np05jPkg/Application/Nx789jWdtArm/WdtArm.inf")
print("[nx789j] WdtArm.efi debug app added")

# ---------- 14. KEP never armed: the boot menu runs as the BootManagerMenu option, for which BDS does NOT signal
# ReadyToBoot, and the menu launches OS loaders with plain LoadImage/StartImage. KernelErrataPatcherLib hooks gBS
# (AllocatePages/ExitBootServices) only from a ReadyToBoot callback -> Windows ran unpatched (ACTLR_EL1 etc. trapped by
# Gunyah = hang right after EBS). Signal ReadyToBoot before every image the menu launches. ----------
ol = PKG / "Application/Np05jBootMenuApp/Np05jOsLauncher.c"
sub(ol, r"(  Status = gBS->LoadImage \(TRUE, gImageHandle, DevPath, NULL, 0, &ImageHandle\);)",
    r"  EfiSignalEventReadyToBoot ();   /* NX789J: arm KEP (see overlay 14) */\n\1")
print("[nx789j] OS launcher signals ReadyToBoot (KEP)")

# ---------- 15. Windows tile runs nx/UsbHost.efi first (USB host role + ACPI USB0), plain bootmgfw as fallback ----------
ol = PKG / "Application/Np05jBootMenuApp/Np05jOsLauncher.c"
BS2 = chr(92) * 2
def cpath(*parts): return 'L"' + BS2 + BS2.join(parts) + '",'
winline = cpath("EFI", "Microsoft", "Boot", "bootmgfw.efi")
usbline = cpath("EFI", "nx", "UsbHost.efi")
sub(ol, "( *)(" + re.escape(winline) + ")",
    lambda m: m.group(1) + usbline + chr(10) + m.group(1) + m.group(2))
print("[nx789j] Windows tile -> UsbHost.efi")

# ---------- 16. auto-boot Windows after a countdown (tools/patches/autoboot.c) ----------
bm = PKG / "Application/Np05jBootMenuApp/Np05jBootMenu.c"
s = bm.read_text(encoding="utf-8")
code = Path("/mnt/c/zte/woa-redmagic/tools/patches/autoboot.c").read_text(encoding="utf-8")
m = re.search(r"EFI_STATUS\s*\nEFIAPI\s*\nUefiMain \(", s)
call = re.search(r"CheckAutoLaunchHandoff \(&Ctx\);\s*\n\s*Np05jUiDrainInput \(&Ctx\);", s)
if not m or not call or "NxAutoBootWindows" in s: die("overlay 16: anchors not found")
s = s[:call.end()] + "\n  NxAutoBootWindows (&Ctx);" + s[call.end():]
s = s[:m.start()] + code.replace("\r", "") + s[m.start():]
bm.write_text(s, encoding="utf-8")
print("[nx789j] auto-boot Windows after countdown")

# ---------- 17. give Windows the RAM Android owns (12 GB SKU: 10.63 -> ~11.1 GiB usable) ----------
# Checked against our Android memblock (live/memblock.txt): every range below is in Linux's /memory (not hyp/TZ owned)
# and not NOMAP. Display_Reserved (scan-out buffer), RamConsole and the ADSP/PIL carve-outs 0x8BA00000-0xA2880000 stay.
mm17 = PKG / "Library/MemoryMapLib/MemoryMapLib.c"
CONV = "AddMem, SYS_MEM, SYS_MEM_CAP, Conv, WRITE_BACK_XN},"
sub(mm17, r'\{"qdss_apps", 0x82800000, 0x02000000, [^\n]*', '{"qdss_apps", 0x82800000, 0x02000000, ' + CONV)
sub(mm17, r'\{"PIL_Reserved", 0x89E00000, 0x19700000, ([^\n]*)',
    '{"NxRam_PilLo", 0x89E00000, 0x01C00000, ' + CONV + '\n'
    r'  {"PIL_Reserved", 0x8BA00000, 0x16E80000, \1' + '\n'
    '  {"NxRam_PilHi", 0xA2880000, 0x00C80000, ' + CONV)
sub(mm17, r'\{"Display_Demura", 0xA3500000, 0x02C80000, [^\n]*', '{"Display_Demura", 0xA3500000, 0x02C80000, ' + CONV)
sub(mm17, r'\{"trust_ui_vm", 0xF3800000, 0x04400000, [^\n]*', '{"trust_ui_vm", 0xF3800000, 0x04400000, ' + CONV)
sub(mm17, r'\{"oem_vm", 0xF7C00000, 0x04C00000, [^\n]*', '{"oem_vm", 0xF7C00000, 0x04C00000, ' + CONV)
# combined layout: the boot image ABL loaded at 0xA8000000 is only needed until the OS loader runs -> BootServicesData
if os.environ.get("NX789J_LAYOUT") == "combined":
  sub(mm17, r'\{"Kernel", 0xA8000000, 0x10000000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, WRITE_BACK_XN\},',
    '{"Kernel", 0xA8000000, 0x10000000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK_XN},')
# Android marks 0x8_8000_0000 + 2 MiB NOMAP; Windows used it as RAM until now
sub(mm17, r'(\n\s*\{"hyp_high_gap1",)',
    '\n  {"nx_nomap_880", 0x880000000, 0x00200000, HobOnlyNoCacheSetting, MEM_RES, UNCACHEABLE, Reserv, UNCACHED_UNBUFFERED_XN},' + r'\1')
print("[nx789j] memory map: qdss/PIL tails/demura/VM carve-outs -> Conv, boot image -> BsData, 0x880000000 reserved")

# ---------- 18. CPU low-power idle: ACPI _LPI (PSCI retention states from the Android DT), see tools/patches/lpi_asl.py ----------
# NX789J_LPI = full (default: core + cluster + system containers) | core (per-CPU only) | off
import subprocess
lpi_mode = os.environ.get("NX789J_LPI", "full")
if lpi_mode != "off":
    sys.path.insert(0, str(WR / "tools/patches"))
    import lpi_asl
    acpi = WS / "Silicium-ACPI/Platforms/ZTE/nubia_np05j"
    asl = acpi / "DSDT.asl"
    asl.write_text(lpi_asl.patch(asl.read_text(encoding="utf-8"), lpi_mode), encoding="utf-8")
    r = subprocess.run(["iasl", "-p", str(acpi / "DSDT"), str(asl)], capture_output=True, text=True)
    if r.returncode != 0 or "Compilation successful" not in r.stdout + r.stderr:
        die("overlay 18: iasl failed:\n" + r.stdout + r.stderr)
    print("[nx789j] DSDT: _LPI %s (WFI + core ret%s), DSDT.aml rebuilt" % (lpi_mode, " + CL5 + APPS_PC" if lpi_mode == "full" else ""))
