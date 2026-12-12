# What works: status at park time (2026-12-11)

Hardware: RedMagic 10S Pro (same hardware as the 10 Pro), NX789J, Snapdragon 8 Elite (SM8750), Gunyah hypervisor, 12 GB / 256 GB.
Windows 11 ARM64 build 26300, booted natively from the phone's internal UFS (dual-boot with Android).

Legend: ✅ works · 🟡 works with limits · ❌ does not work / not started

## Boot

| Feature | State | Notes |
|---|---|---|
| Dual-boot picker (Android / UEFI) | ✅ | Combined BOOT image on `boot_a`: 3 s picker, Vol-Up = Android, Vol-Down = UEFI, Power = confirm, default Android. Android boots untouched. |
| UEFI (Mu-Silicium, from WyUEFI's NP05J port) | ✅ | Portrait menu, Windows autoboot, Android passthrough. UEFI fastboot for ESP updates. |
| Windows boot from internal UFS | ✅ | ~30-45 s to desktop. Test-signing mode. |
| Crash / hang recovery | 🟡 | Bugcheck → auto reboot (`nxwdt`). A hard hang → Gunyah watchdog bite → ZTE dump mode; recovering from that needs the PC script `tools/win/dumpwatch.ps1`, otherwise force-restart (hold Power). |
| RAM | ✅ | 11.4 GB visible of 12 GB (the rest belongs to the hypervisor and firmware). |

## Core

| Feature | State | Notes |
|---|---|---|
| Display | 🟡 | GOP framebuffer (Basic Display Adapter), 1216×2688 portrait, no brightness control, no GPU acceleration. |
| GPU (Adreno 830) | ❌ | Research only (`gpu/RESEARCH.md`). |
| CPU, all 8 cores | ✅ | |
| CPU frequency scaling | ✅ | `nxclk` governor: 384 MHz–3.53 GHz (cores 0-5), 1.02–4.47 GHz (cores 6-7). Follows the Windows power mode. Qualcomm firmware handles thermal limits. |
| CPU deep idle | 🟡 | ACPI `_LPI` core retention (~97 % residency). Full apps power collapse is not reached. |
| Temperatures + fan | ✅ | `nxtemp`: reads SoC/battery temperatures and runs the built-in fan when warm. |

## Input

| Feature | State | Notes |
|---|---|---|
| Touchscreen | ✅ | `nxtouch`: multi-touch, palm rejection, works after display off/on. Raw THP frames are decoded in the driver. |
| Power + volume keys | ✅ | `nxkeys` (read-only SPMI observer). |
| USB keyboard / mouse / hub | ✅ | Before the drivers are installed: only through a separately powered, non-PD USB 2.0 hub (the UEFI cannot source 5 V). With `nxbatt` + `nxucm` installed, USB-PD hubs work too. |
| Fingerprint, shoulder triggers, slider | ❌ | |

## Connectivity

| Feature | State | Notes |
|---|---|---|
| Wi-Fi 2.4 GHz | ✅ | Native Windows Wi-Fi UI (network list, connect, signal) through `nxwifi` (WiFiCx) + `nxpeach`. WPA2-PSK, 802.11n HT20, ~40-50 Mbit/s, 0 loss over a 60-minute soak, auto-reconnect. |
| Wi-Fi 5 GHz / 6 GHz | ❌ | The firmware boots and scans, but the 5 GHz phy receives nothing. Research in `ui/wifi5g/`. |
| Wi-Fi WPA3, enterprise, hotspot | ❌ | |
| Bluetooth | 🟡 | `nxbt` → Windows' inbox Bluetooth stack. Pairing, BLE scan, A2DP audio to headphones (3.2 Mbaud UART) work. Hands-free/SCO calls do not. |
| USB link to a PC | 🟡 | `nxlink`: the phone runs as a USB device, and the PC tool `nxlinkpc` forwards TCP ports (e.g. SSH). USB 2.0 High Speed only. It sometimes drops; the PC side recovers it when it runs elevated. |
| USB-C role switching | ✅ | `nxucm` (UcmCx): host role for hubs and peripherals, device role when plugged into a PC. |
| USB 3 (SuperSpeed) | 🟡 | Works in one plug orientation only (no Type-C lane mux under Windows). |
| USB Ethernet (RTL8153 on a hub) | ✅ | Inbox driver. |
| Mobile data, calls, SMS, SIM | ❌ | Modem not started. |
| NFC, GPS | ❌ | |

## Power

| Feature | State | Notes |
|---|---|---|
| Charging | ✅ | USB-PD fast charging (18 V, ~40 W measured): the UEFI boot app starts the ADSP, which runs the charger firmware. |
| Battery % and status | ✅ | `nxbatt`: percentage, charging state, rate, voltage, temperature, health, cycle count, estimated runtime. Taskbar icon works. |
| Screen-on idle power | 🟡 | ~1.3 W whole phone (screen on, Wi-Fi associated). |
| Modern Standby / sleep | ❌ | **Open bug.** After a few minutes with the screen off, the phone never wakes up and needs a forced restart. Short screen off/on is fine. Disable standby; see [KNOWN-ISSUES](KNOWN-ISSUES.md). |
| Hibernate | ❌ | Not tested. |

## Multimedia and sensors

| Feature | State | Notes |
|---|---|---|
| Speakers, earpiece, microphones, 3.5 mm jack | ❌ | No audio endpoint on the phone itself. Bluetooth A2DP and USB audio devices work. |
| Cameras | ❌ | |
| Sensors (accelerometer, gyroscope, light, proximity) | ❌ | No auto-rotate. Rotate manually in Display settings. |
| Vibration | ❌ | |

## Driver versions in the release

| Driver | Version | Device |
|---|---|---|
| nxpeach (Wi-Fi chip: PCIe/MHI/QMI/WMI) | 0.22.3.1 | `PCI\VEN_17CB&DEV_110E` |
| nxwifi (WiFiCx front end) | 0.1.7.0 | `root\nxwifi` |
| nxbatt (ADSP battmgr battery + UCSI bridge) | 0.4.2.0 | `root\nxbatt` |
| nxtouch (GT9916 touch) | 0.32.3.0 | `ACPI\NXTS0001` |
| nxkeys (power/volume keys) | 0.1.2.0 | `root\nxkeys` |
| nxbt (Bluetooth UART transport) | 0.1.39.0 | `root\nxbt` |
| nxucm (USB-C connector manager) | 0.1.4.0 | `ACPI\NXUC0001` |
| nxclk (CPU DVFS), nxtemp (fan/temps), nxwdt (crash/hang recovery) | — | kernel services (no INF) |
| UsbHost.efi (UEFI boot app: USB, PCIe0, ADSP start, ACPI patches) | 2026-12-05 | `\EFI\nx\` on the ESP |

Full engineering detail: [`PLAN.md`](../PLAN.md) (dated log) and the per-driver `RESULTS.md` / `TEST.md` under `ui/`.
