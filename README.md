# nx789j-woa — Windows 11 ARM64 on the RedMagic 10 Pro / 10S Pro (NX789J, Snapdragon 8 Elite / SM8750)

Work-in-progress port of **native, bare-metal Windows 11 ARM64** to the nubia RedMagic 10 Pro / 10S Pro (NX789J, same hardware; developed on a 10S Pro), dual-booted
with Android. UEFI is chainloaded from the boot partition by the stock ABL (like a Linux kernel); XBL, the primary
bootloader and every anti-rollback-bearing image stay untouched.

> **Project status: active (2027-01-01).** Usable as a small Windows tablet with 3D graphics: the Adreno 830 runs the desktop at
> 144 Hz with Direct3D, Vulkan and OpenGL, the speakers play and a microphone records. Touch, keys, Wi-Fi (2.4 and 5 GHz), battery and charging, Bluetooth headsets (music and microphone)
> and USB work too. Sleep and waking with the power button work, and the picture turns with the phone. Counter-Strike: Global Offensive and Counter-Strike 2 are the games tested so far. Still missing: the headphone jack, cameras and the modem.
>
> **Warning.** This is research code for one specific phone. It talks to PMIC rails, PCIe PHYs, the SMMU and boot
> partitions directly. Using it on other hardware, or without a verified EDL backup/restore path, can brick a device.
> Nothing here is supported. Never flash XBL/ABL/TZ/HYP/modem or any anti-rollback image: the ARB fuse is one-way.
> **Read [DISCLAIMER.md](DISCLAIMER.md) before doing anything.**

## Documentation

| Doc | What |
| --- | --- |
| [docs/STATUS.md](docs/STATUS.md) | **What works**: a feature-by-feature table and the driver versions |
| [docs/INSTALL.md](docs/INSTALL.md) | **Install guide**: backups, firmware extraction, UEFI + Windows image build, carve + flash over EDL |
| [docs/POST-INSTALL.md](docs/POST-INSTALL.md) | Driver and helper-task setup under Windows |
| [docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md) | Open bugs, workarounds, things that crash the phone |
| [docs/RESTORE-ANDROID.md](docs/RESTORE-ANDROID.md) | Uninstall: back to plain Android, with or without a wipe |
| [install/edl/](install/edl/) | The Firehose XMLs used for the carve / restore (sector numbers are for a 256 GB unit) |
| [Releases](https://github.com/devnotcc/nx789j-woa/releases) | Prebuilt, test-signed driver packages, the `UsbHost.efi` boot app, the `nxlinkpc` PC tool |

## Status (2027-01-01)

Short version below. The full table is in [docs/STATUS.md](docs/STATUS.md).

| Area | State |
| --- | --- |
| UEFI (Mu-Silicium hybrid, from WyUEFI's NP05J port) | boots, portrait boot menu, Windows autoboot, Android passthrough |
| Windows 11 ARM64 | boots from internal UFS, desktop on the GOP framebuffer |
| USB | host mode set up by the UEFI boot app: USB keyboard/mouse/hub work in Windows |
| Network / remote control | native Wi-Fi (below); a USB cable link to a PC (`tools/nxlink`: the phone runs as a USB function, GenericUsbFn on the phone and WinUSB on the PC, TCP ports forwarded over it, e.g. SSH); OpenSSH for remote work |
| USB-C | `ui/usbc`: UCSI client (`nxucsi`, ADSP pmic_glink UCSI 1.1 over nxbatt's GLINK channel) and UcmCx connector (`nxucm`) so Windows switches host/function role on attach |
| Touchscreen | `ui/touch/nxtouch`: Goodix GT9916 (Berlin-D) over QUP SPI with GPI DMA; frames are decoded in the driver and reported through VHF as a Windows multi-touch digitizer. Idle scan drops to 50 frames/s after 1 s without contact. The touch IRQ is pinned to CPU0 (see "Key techniques") |
| Power / volume keys | `ui/keys/nxkeys`: read-only SPMI observer reads of the PMIC key status, reported as HID consumer/system keys |
| Bluetooth | `ui/bt/nxbt`: Qualcomm BT over QUP2 SE6 UART (rampatch/NVM download, 3.2 Mbaud), exposed to Windows' inbox Bluetooth stack; `ui/audio/nxhfp`: headset microphone and call sound. Music, microphone and call sound work with the one headset tested; no real call program tried yet |
| CPU frequency | own DVFS governor (`drivers/nxclk`, SCMI perf via CPUCP): 384 MHz–3.53 GHz on cpu0-5, 1.02–4.47 GHz on cpu6-7 (4.47 GHz is a single-core boost; CPUCP holds 4.09 GHz with both prime cores busy), thermal limiting left to Qualcomm's firmware (optional 90 °C eco cap) |
| CPU idle | ACPI `_LPI` from the device tree's PSCI states (core retention + cluster/system containers, `tools/patches/lpi_asl.py`): Windows idles ~97 % in core retention instead of WFI only; full apps power collapse not reached yet (needs RPMh sleep votes) |
| PCIe0 + Wi-Fi chip ("Peach", `17CB:110E`, WCN7880-class) | link up from UEFI, MSI and DMA under Windows, firmware boots to mission mode over MHI (BHI + BHIe), QRTR/QMI WLFW handshake completes (memory, REGDB, BDF, M3, AUX, QDSS, FW_INIT_DONE), copy engines + HTC + WMI come up and the firmware answers WMI_INIT with **WMI READY** (MAC address read), scan, **WPA2-PSK connect on 2.4 GHz** (auth/assoc, 4-way handshake and GTK in the driver, CCMP keys) and a Windows network adapter (`wifi/nxwlan`, NDIS 6.30 "NX Wi-Fi") give **working internet under Windows: DHCP, 802.11n HT20 (~40 Mbit/s, 72 Mbps link), 0 loss over a 60-minute soak, works as the only route (USB off), survives Modern Standby, automatic reconnect, optional auto-start at boot**. Since 12-05 the native Windows Wi-Fi UI (network list, connect, signal) works through a WiFiCx front end on top of `nxpeach`. Since 12-30 **5 GHz works** (Wi-Fi 5, 80 MHz, two streams, 866 Mbit/s link) and 2.4 GHz uses two streams (`ui/wifir`). The chip sleeps while it is not connected; no power saving yet while connected |
| GPU (Adreno 830) | own drivers: `drivers/nxgpu` (GPU, up to 1200 MHz) and `drivers/nxdisp` (WDDM display driver: 144 Hz, brightness, Task Manager). **Direct3D 9/10/11, Vulkan, OpenGL 4.6** for ARM64, x64 and 32-bit programs; Direct3D 8 and 12 per game. Uses normal shared RAM, nothing is reserved. See [gpu/README.md](gpu/README.md) |
| ADSP, battery, charging | the ADSP (audio DSP, which also runs the charger/fuel-gauge firmware) is started by the UEFI boot app through the firmware's own PIL loader (`wifi/drv/AdspPil.h`), so **USB-PD fast charging works under Windows** (18 V / ~40 W measured). `adsp/nxbatt` talks to it over SMEM GLINK (`PMIC_RTR_ADSP_APPS`, pmic_glink battmgr) and registers a Windows battery: **battery percentage, charging state, voltage, rate, temperature, health and cycle count in Windows** |
| Sleep / Modern Standby | works since 12-27: power button off and on. Tested for almost 9 hours in one go. About 0.44 W while Wi-Fi is off in standby; the chip as a whole does not reach its deepest sleep yet |
| Speakers | `ui/audio/nxaudio`: sound through the ADSP and both AW882xx amplifiers, tuned separately for the earpiece and the bottom speaker, with a volume limit. New, tested on one phone only |
| Microphone | also `ui/audio/nxaudio`: one built-in microphone through the WCD939x codec, SoundWire and the ADSP. No noise reduction or echo cancelling yet. How it works: `ui/audio/MICROPHONE.md` |
| Motion sensor | `ui/sens/nxsens`: the ADSP reads the sensor, `nxbatt` hands the ADSP its settings files (from your own phone), and Windows gets a normal sensor, so the picture turns by itself. Light, gyroscope and compass are not connected to Windows yet |
| Headphone jack, camera, modem | not working |

`PLAN.md` is the full, dated engineering log (hard rules, findings, every hardware test and its result).

## Layout

| Path | What |
| --- | --- |
| `PLAN.md` | engineering log, newest entries at the end |
| `tools/` | UEFI workspace overlay (`nx789j_overlay.py`, `build_nx789j.sh`), partition/FV tools, small UEFI apps (`usbhost`, `fbtest`, `kepprobe`, `cpufreq`, `wdtarm`, `bootw`), the autoboot menu patch, Windows-side helper scripts (`tools/win`) |
| `tools/usbhost/` | `UsbHost.efi`: runs before Windows; USB role/power, PCIe0 bring-up (`PcieSeq.h`, generated from a stock-kernel register trace), ACPI patches, one-shot experiment flags in `\EFI\nx\` |
| `routeb/selector/` | early boot selector (Android vs UEFI) chainloaded by ABL, adapted from WyUEFI's `uefi/handoff/bootselect` |
| `drivers/` | small Windows test drivers (clock/RPMh/peek) and PCIe/PHY analysis scripts |
| `wifi/nxwlan/`, `wifi/nxlink.h` | `nxwlan` NDIS virtual Ethernet miniport ("NX Wi-Fi") and its callback-object link to `nxpeach` mode 10 |
| `wifi/drv/` | `nxpeach` KMDF driver for the Wi-Fi chip, the UEFI side of its interrupt/DMA setup (`PeachV2m.h`, `PeachSmmu.h`, `stage_*.py`, `build_*.sh`), test runbook `TEST.md`, design notes and the task briefs |
| `adsp/nxbatt/` | `nxbatt` WDM battery miniport: SMEM partition parsing + item allocation (TCSR mutex), GLINK over SMEM FIFOs with IPCC doorbell (polled), battmgr property queries, battery class |
| `gpu/`, `drivers/nxgpu/`, `drivers/nxdisp/` | graphics: overview and licences in `gpu/README.md`; `gpu/RESEARCH.md` is the old plan, kept for reference |
| `ui/audio/` | speaker and microphone driver `nxaudio` and its hardware tests `nxsnd` and `nxmic` |
| `re/` | small reverse-engineering helpers |
| `ui/` | newer Windows drivers: `touch/nxtouch`, `keys/nxkeys`, `bt/nxbt`, `usbc` (nxucsi, nxucm), `wifir/nxwifi` (WiFiCx front end for the native Wi-Fi UI) + `wifir/nxpeach` (older versions in `wifi/`), `power/nxbatt`, `power/nxclk`, `sens/nxsens` (motion sensor); most with design notes / test runbooks |
| `tools/nxlink/` | USB cable link: `phone/nxlink.cs` (service on the phone), `pc/nxlinkpc.cs` (PC side, port forwarder + watchdog) |
| `drivers/nxwdt/`, `drivers/nxtemp/` | crash/hang recovery (PSCI reset after the dump, Gunyah virtual watchdog); temperatures + fan |
| `drivers/nxufs/` | trains the storage link, which Windows leaves out at this phone's speed (storage hung when hot) |
| `ui/wifir/` | **current Wi-Fi drivers**: nxpeach 0.28 and nxwifi 0.3.3, 2.4 and 5 GHz |
| `ui/wifi5g/` | how 5 GHz was found: seven rounds in `RESULTS.md`, the last one works. `nxpeach` in there is the old 0.22.3.1; leave all `W5*` switches at 0 |
| `ui/wifips/` | Wi-Fi station power-save parameter experiment (nxpeach 0.22.0.0 branch, not deployed) |
| `ui/usbreset/` | analysis of the USB link drops and `nxusbq`, an experimental DWC3 filter (built, not installed or tested) |
| `install/`, `docs/` | EDL XMLs, the ACPI override table used at park time, install / status / restore docs |

## Key techniques worth knowing (details in `PLAN.md`)

- **Pin line interrupts to one CPU under Gunyah.** Windows interrupt steering moving a GPIO summary interrupt between cores left it stuck pending in the hypervisor's virtual GIC: the driver's ISR stopped being called after ~7 minutes and the stuck interrupt woke cores 20-60k times/s (heat, battery drain, prime cores clocked up). An `Interrupt Management\Affinity Policy` (`DevicePolicy` 4, one CPU) in the INF fixes both (`ui/touch/nxtouch/nxtouch.inf`). Do not read GICD/GICR from a Windows driver: Gunyah owns them and the phone crashes.
- **MSI without an ITS.** Under Gunyah the GIC ITS is unusable from EL1 (access raises an SError). The boot app adds a
  MADT **GIC MSI frame** (GICv2m style, SPI 178) whose doorbell address is caught by the PCIe controller's DesignWare
  internal MSI receiver, so Windows' own GICv2m support delivers PCIe MSIs. `PCI0._OSC` is patched so `pci.sys` uses
  its compatibility Express path (the root port stays hidden).
- **DMA without an IORT.** The booted ACPI has no IORT, so Windows never programs the apps SMMU and DMA adapters return
  physical addresses. Firmware leaves `sCR0.USFCFG=1` (unmatched streams fault) and only a few stream entries. The
  driver adds one SMR for the PCIe0 SIDs (0x1400/0x1401) that shares the UFS context bank (identity for HLOS RAM).
- **Wi-Fi firmware quirks found so far.** Peach asserts ~30 ms after mission mode unless an RDDM (ramdump) buffer is
  registered before BHI; it needs the PMIC 32 kHz sleep clock (PMK8550 GPIO3 func1); QMI host memory must be 64 KiB
  aligned below 0xB0000000; no board-info TLV means board id 0xFF (`bdwlan.eff`); TME-L answers 0x53 (continue, as stock
  CNSS does); FW_INIT_DONE only arrives after the QDSS v2 trace config is sent.
- **One-shot experiments.** Risky features only run when a flag file exists on the ESP (`\EFI\nx\pcie-once`,
  `peach-v2m-once`, `smmu-once`, `stay`); the boot app deletes it before acting, so a hang never repeats.

## Not included (obtain yourself; not redistributable)

Stock ZTE/nubia/Qualcomm firmware and DXE binaries (`uefi_a`, `abl`, panel XML, Wi-Fi, GPU and audio amplifier firmware), Windows media,
Microsoft binaries/symbols, WDK/SDK packages, EDL programmers, device dumps and logs, the boot splash assets, signing
keys and certificates. Scripts that reach the phone use the placeholder `PHONE_IP`; set your own address and SSH key.

## Build overview

- UEFI: stage WyUEFI's NP05J hybrid workspace, then run `tools/nx789j_overlay.py` (swaps in your device's own stock
  DXEs, panel and memory map) and `tools/build_nx789j.sh` / `tools/build_routeb.sh`.
- Boot apps (`UsbHost.efi`, test apps): EDK2/Mu application builds; Wi-Fi experiment build via `wifi/drv/build_v2m.sh`.
- Windows drivers: WSL clang + lld-link against the WDK NuGet packages (`drivers/build.sh`, `wifi/drv/build.sh`),
  test-signed with `Package.ps1` (test signing on the target).

## Credits

See [CREDITS.md](CREDITS.md). This port stands on Project-WyUEFI's SM8750/NP05J work, Project Mu / Mu-Silicium / EDK2,
the Linux kernel's Qualcomm drivers and device trees, and the OnePlus Open Windows project's published research.

## License

Original files: MIT (see [LICENSE](LICENSE)). Files carrying their own SPDX header (BSD-2-Clause-Patent, GPL-2.0-only,
GPL-2.0) keep that license. **The graphics parts have their own licences (GPL-2.0 for `drivers/nxgpu`, AGPL-3.0 for `gpu/umd`,
others for the patches): see [gpu/README.md](gpu/README.md).** See CREDITS.md for third-party origins.
