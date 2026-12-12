# Round UI-2: touchscreen on the NX789J under Windows 11 ARM64 (SM8750)

Goal: the built-in touchscreen works in Windows as a normal HID touch screen (tap, drag, multi-touch, on-screen
keyboard), with no Android/THP userspace.

## Rules (hard, same as round UI-1)
- Write ONLY inside `C:\zte\woa-redmagic\ui\touch\`. Read anything under `C:\zte\woa-redmagic\` (and the web for
  public sources: upstream Linux, Microsoft docs, WDK samples). Modify nothing else; copy what you want to change.
- Do NOT connect to, flash, reboot or write to the phone (no adb/fastboot/EDL/SSH/network to it). The owner's
  other agent builds, signs, installs and tests what you write and reports results back into this folder.
- Never touch firmware partitions, boot images, UEFI, the ESP, XBL, anti-rollback anything. Do NOT write the touch
  IC's flash/firmware (no firmware update path at all), and never touch PMIC/charger registers except the two touch
  LDO votes named below (through RPMh only).
- No sign-ups, purchases, publishing, uploads.
- Toolchain: ARM64 kernel drivers build in WSL with clang-19 + lld-link against the NuGet WDK/SDK in `..\..\sdk\pkg`
  (copy the pattern of `..\usbc\build.sh` = KMDF 1.33, or `..\power\nxbatt\build.sh` = WDM). KMDF libs, VHF
  (`vhfkm.h`, VhfKmStub / vhfkm.lib if present in sdk\pkg) and SPB headers are in `sdk\pkg\wdk`. Keep
  `void *volatile NxRelocAnchor = (void *)DriverEntry;` and `/include:NxRelocAnchor` like the other drivers.
- Small testable steps, each with a `TEST.md` step the owner can run exactly (install, what to read, rollback) and
  registry debug counters under `Services\<driver>\Parameters` (no screen access for the tester-agent; a crash
  auto-reboots the phone, so flush a breadcrumb with ZwFlushKey before every risky first hardware touch).
- Write `ui\touch\done-1` (step 1 ready), `done-2`, ... when a step is ready for testing, and a final
  `ui\touch\done` when everything is finished. Put questions for the owner in `ui\touch\QUESTIONS.md`.

## Hardware facts (from the phone's Android device tree `..\..\dt\live.dts` around line 24230, and the live DSDT)
- Touch IC: **Goodix GT9916** (Android driver `goodix_thp` = Goodix "Berlin" family; mainline Linux supports
  GT9916 over SPI as `drivers/input/touchscreen/goodix_berlin_core.c` + `goodix_berlin_spi.c`; use those as the
  protocol reference). Android here uses THP (raw frames processed in userspace) - we want the IC's normal
  coordinate-report mode as mainline uses it. Find out if the IC firmware supports it; if not, say so early.
- Bus: **QUP GENI serial engine at 0x00A90000 (size 0x4000)** in SPI mode (`qcom,spi-geni`), IRQ GIC SPI 0x165
  (GSIV 0x185 = 389), SE clock = GCC clock index 0x60 in the SM8750 GCC binding (look up the name/offset in upstream
  `include/dt-bindings/clock/qcom,sm8750-gcc.h` + `drivers/clk/qcom/gcc-sm8750.c`). SPI mode 0, 8 bits/word,
  max 20 MHz for the IC (`spi-max-frequency = 0x1312d00`), CS 0. GPI DMA exists but use FIFO/PIO mode
  (mainline `spi-geni-qcom.c` FIFO path + `qcom-geni-se.c` are the reference; the SE firmware is already loaded
  by the boot chain on most QUPs - verify by reading GENI registers first).
- Pins: TLMM base 0x0F100000, one 0x1000 tile per GPIO (CFG at +0, IN_OUT at +4, INTR_CFG +8, INTR_STATUS +0xC).
  Reset = **GPIO 161** (tile 0x0F1A1000, active low), IRQ = **GPIO 162** (tile 0x0F1A2000, falling edge).
  The SE's SPI pins are GPIOs 48-51 (tiles 0x0F130000-0x0F133000; function select = the QUP function, find the
  number in upstream `pinctrl-sm8750.c`). Windows has NO Qualcomm GPIO/TLMM or QUP/SPI driver on this phone, so the
  driver must program these registers itself (polling the IRQ pin level, or the TLMM summary interrupt if you can
  route it; polling at ~120 Hz while touched and a slow poll when idle is acceptable for v1).
- Power: vdd/iovdd = PMIC `pm_humu_l4` 1.8 V, avdd = `pm_humu_l14` 3.2 V, both RPMh VRM regulators. They may
  already be on after UEFI (the display works). Step 1 must find that out without changing anything; voting them
  on (RPMh TCS write, see how `..\..\tools\..` / PLAN.md entries about RPMh `clka1` were done) is a later step.
- ACPI today (`..\..\live\dsdt_urspld.dsl`): `\_SB.SPI4` (_HID QCOM0E24, MMIO 0xA90000, GSIV 0x185) and
  `\_SB.TPL0` (_HID SYNA3930, MMIO = the TLMM tiles above) are mutually exclusive via a `TSEN` flag; currently
  TSEN=0 so SPI4 is present and TPL0 is not. You may propose a DSDT change (new single device, e.g. `_HID NXTS0001`,
  with all MMIO + the GSIV) as a `.dsl` patch in your folder; the owner compiles and installs it.
- Display: 1216 x 2688 portrait panel (`rm692h5`), touch range from DT: max-x 0x4c00, max-y 0xa800 (scale down).

## Deliverables
1. `DESIGN.md`: driver model (recommended: one KMDF driver doing GENI SPI + Goodix Berlin + reporting through VHF as a
   HID multi-touch digitizer with a proper report descriptor incl. Contact Count Maximum + Windows certification-
   style touch usages, so Windows enables touch input and the on-screen keyboard), power-up sequence, polling vs IRQ.
2. Step 1 (read-only probe): driver or tool that maps the SE/TLMM/GCC registers read-only and logs: SE firmware
   loaded? protocol (GENI_FW_REVISION), clock enabled?, pin configs of 48-51/161/162, current reset/IRQ levels.
3. Step 2: SPI transfers working (read the GT9916 chip ID / firmware version via the Berlin protocol).
4. Step 3: touch reports -> HID through VHF; `TEST.md` with the exact install/rollback.
5. Step 4 (stretch): IRQ-driven instead of polling, suspend/resume with the display (Modern Standby).
