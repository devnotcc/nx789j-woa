# What works (2027-01-02)

Hardware: RedMagic 10S Pro (same hardware as the 10 Pro), NX789J, Snapdragon 8 Elite (SM8750), Gunyah hypervisor, 12 GB / 256 GB.
Windows 11 ARM64 build 26300, booted natively from the phone's internal UFS (dual-boot with Android).

Legend: ✅ works · 🟡 works with limits · ❌ does not work / not started

## Boot

| Feature | State | Notes |
|---|---|---|
| Dual-boot picker (Android / UEFI) | ✅ | Combined BOOT image on `boot_a`: 3 s picker, Vol-Up = Android, Vol-Down = UEFI, Power = confirm, default Android. Android boots untouched. |
| UEFI (Mu-Silicium, from WyUEFI's NP05J port) | ✅ | Portrait menu, Windows autoboot, Android passthrough. UEFI fastboot for ESP updates. |
| Windows boot from internal UFS | ✅ | ~30-45 s to desktop. Test-signing mode. |
| Windows updates | 🟡 | The December 2026 update (26300.10251) was installed and works. Check each update before the restart: [POST-INSTALL step 13](POST-INSTALL.md#13-windows-updates). |
| Crash / hang recovery | 🟡 | Bugcheck → auto reboot (`nxwdt`). A hard hang → Gunyah watchdog bite → ZTE dump mode; recovering from that needs the PC script `tools/win/dumpwatch.ps1`, otherwise force-restart (hold Power). |
| RAM | ✅ | 11.4 GB visible of 12 GB (the rest belongs to the hypervisor and firmware). |

## Core

| Feature | State | Notes |
|---|---|---|
| Display | ✅ | `nxdisp`: 1216×2688 at 144 Hz, lower resolutions, landscape, brightness slider. Brightness goes down by itself when the battery reaches 60 °C. |
| GPU (Adreno 830) | ✅ | `nxgpu`: 160-1200 MHz by load, shares normal RAM, recovers from hung programs, slows down at 110 °C (as under Android) or with the battery at 60 °C. The release limits it to 900 MHz unless you ask for more, because not every chip is made for 1200. |
| Direct3D 9/10/11, OpenGL 4.6, Vulkan | ✅ | For ARM64, x64 and 32-bit programs, system-wide. |
| Direct3D 8 and 12 | 🟡 | Per game: drag the game's .exe onto the desktop shortcut. Direct3D 12: feature level 12_0; 546 of 585 vkd3d-proton tests pass. |
| Real games | 🟡 | Two tested, with the files of 2026-12-30. **Counter-Strike: Global Offensive** (legacy, 32-bit, Direct3D 9): about 130 fps in a 4-minute match with bots (67-76 before). **Counter-Strike 2** (64-bit, Direct3D 11, 2688x1216): about 85 fps on an empty Dust 2, average of four places (76 before, measured once). The files of 2027-01-01 add about 4 %: 85.2 -> 88.5 fps, average of three places (one run before, two after: 89.3 and 87.7). At 1200 MHz (`-FullSpeed`), cooled down before each run; hot or at 900 MHz it is slower. The first minutes after a driver update are slow, because games prepare their shaders again. Longest runs: 15 minutes CS:GO (older files), 9 minutes CS2 (older files). Launch options: [guide](POST-INSTALL.md). FurMark (1080p, 31-35 fps from cool) and Superposition (1080p Medium, 3025 points) have run too. |
| Storage (UFS) | ✅ | Windows' own driver at full speed (4.4 GB/s). `nxufs` sets up the link, without it the storage stops answering when hot. |
| Memory speed | ✅ | `nxclk` now raises the RAM speed with load: copying 2.6 → 20 GB/s. |
| CPU, all 8 cores | ✅ | |
| CPU frequency scaling | ✅ | `nxclk` governor: 384 MHz–3.53 GHz (cores 0-5), 1.02–4.47 GHz (cores 6-7). Follows the Windows power mode. Qualcomm firmware handles the hard thermal limits. |
| CPU deep idle | 🟡 | ACPI `_LPI` core retention (~97 % residency). Full apps power collapse is not reached. |
| Temperatures + fan | ✅ | `nxtemp`: reads SoC/battery temperatures and runs the built-in fan when warm. |

## Input

| Feature | State | Notes |
|---|---|---|
| Touchscreen | ✅ | `nxtouch`: multi-touch, palm rejection, works after display off/on. Raw THP frames are decoded in the driver. |
| Power + volume keys | ✅ | `nxkeys` (read-only SPMI observer). |
| USB keyboard / mouse / hub | ✅ | Before the drivers are installed: only through a separately powered, non-PD USB 2.0 hub (the UEFI cannot source 5 V). With `nxbatt` + `nxucm` 0.1.8 installed and USB power saving off, USB-PD hubs with keyboard, mouse and Ethernet work and come back after a replug. |
| Fingerprint, shoulder triggers, slider | ❌ | |

## Connectivity

| Feature | State | Notes |
|---|---|---|
| Wi-Fi 5 GHz | ✅ | New in `nxpeach` 0.28 + `nxwifi` 0.3.3: Wi-Fi 5, 80 MHz, two streams, 866 Mbit/s link, about 150-260 Mbit/s in file copies over SSH. Used on its own when the signal is good enough (-70 dBm), otherwise 2.4 GHz. Tested with one router. No radar (DFS) channels. |
| Wi-Fi 2.4 GHz | ✅ | Native Windows Wi-Fi UI (network list, connect, signal) through `nxwifi` (WiFiCx) + `nxpeach`. WPA2-PSK, 802.11n 20 MHz, now two streams: 144 Mbit/s link, about 80 down / 55 up Mbit/s in file copies (46 before). Auto-reconnect. |
| Wi-Fi 6 GHz, Wi-Fi 6 / 7 speeds, WPA3, enterprise, hotspot | ❌ | |
| Bluetooth headsets | ✅ | Music, microphone and call sound, in Windows' own settings and volume control. `nxbt` (radio, Windows' inbox stack) + `nxhfp` (microphone and calls, new). Tested with one headset (Sony LinkBuds S): reconnects by itself after a restart, after standby and after switching Bluetooth off and on. A call with a real call program has not been tested. |
| Other Bluetooth devices | 🟡 | Scanning and pairing worked with earlier versions. Mouse, keyboard, game controller and two headsets at once are not tested. |
| USB link to a PC | 🟡 | `nxlink`: the phone runs as a USB device, and the PC tool `nxlinkpc` forwards TCP ports (e.g. SSH). USB 2.0 High Speed only. It sometimes drops; the PC side recovers it when it runs elevated. |
| USB-C role switching | ✅ | `nxucm` (UcmCx): host role for hubs and peripherals, device role when plugged into a PC. |
| USB 3 (SuperSpeed) | ✅ | Works with the plug either way round (reported by the owner, 2026-12-30). |
| USB Ethernet (RTL8153 on a hub) | ✅ | Inbox driver. |
| Mobile data, calls, SMS, SIM | ❌ | Modem not started. |
| NFC, GPS | ❌ | |

## Power

| Feature | State | Notes |
|---|---|---|
| Charging | ✅ | USB-PD fast charging (18 V, ~40 W measured): the UEFI boot app starts the ADSP, which runs the charger firmware. |
| Battery % and status | ✅ | `nxbatt`: percentage, charging state, rate, voltage, temperature, health, cycle count, estimated runtime. Taskbar icon works. |
| Screen-on idle power | 🟡 | ~1.3 W whole phone (screen on, Wi-Fi associated). |
| Modern Standby / sleep | ✅ | Since 12-27: the power button switches the screen off and wakes the phone, touch is back after 0.3 s. Longest standby tested: 8 hours 50 minutes. Windows switches Wi-Fi off after 10-20 minutes of standby; from then on the phone needs about 0.44 W (0.70 W without the new `WlanIdlePs`), which should be 1.5-1.8 % of battery per hour. Measured on one phone in one night, with an extra test setting for the processor's sleep that is not in the release and showed no saving of its own. The deepest sleep of the chip is not reached. |
| Hibernate | ❌ | Switches the phone off, and the next start may hang. Switch it off: `powercfg /h off` (the scripts do it). |

## Multimedia and sensors

| Feature | State | Notes |
|---|---|---|
| Speakers | 🟡 | `nxaudio`: 48 kHz stereo, own tuning for the earpiece and the bottom speaker, limits for bass, peaks and heat. About 4 dB below Android's amplifier setting. Not tested for hours at full volume. |
| Microphone | 🟡 | New in `nxaudio` 0.3.1: one built-in microphone, 48 kHz mono, for every program. No noise reduction and no echo cancelling yet, so calls on the speaker may echo. Recording after standby not tested. |
| 3.5 mm jack, the other built-in microphones | ❌ | Bluetooth headsets and USB audio devices work. |
| Cameras | ❌ | |
| Motion sensor, auto-rotate | ✅ | New: `nxsens`. Needs the sensor settings from your own phone (POST-INSTALL step 11). |
| Gyroscope, compass, light, proximity | ❌ | The ADSP can read them, but Windows does not get them yet. No automatic brightness. |
| Vibration | ❌ | |

## Driver versions in the release

| Driver | Version | Device |
|---|---|---|
| nxpeach (Wi-Fi chip: PCIe/MHI/QMI/WMI) | 0.30.0.0 | `PCI\VEN_17CB&DEV_110E` |
| nxwifi (WiFiCx front end) | 0.3.3.0 | `root\nxwifi` |
| nxbatt (ADSP battmgr battery + UCSI bridge + audio and sensor link) | 0.6.14.0 | `root\nxbatt` |
| nxtouch (GT9916 touch) | 0.33.0.0 | `ACPI\NXTS0001` |
| nxkeys (power/volume keys) | 0.1.5.0 | `root\nxkeys` |
| nxbt (Bluetooth UART transport) | 0.1.46.0 | `root\nxbt` |
| nxhfp (Bluetooth headset microphone and calls) | 0.1.6.0 | `root\nxhfp` |
| nxucm (USB-C connector manager) | 0.1.8.0 | `ACPI\NXUC0001` |
| nxgpu (GPU) | 7.43 | kernel service (no INF) |
| nxdisp (display, Direct3D, OpenGL) | 2.367 | `ACPI\NXGP0001` |
| nxaudio (speakers, microphone) | 0.3.1 | `root\nxaudio` |
| nxsens (motion sensor) | 0.1.5.0 | `root\nxsens` |
| nxclk (CPU + RAM speed), nxtemp (fan/temps), nxwdt 1.4 (crash/hang recovery), nxufs (storage link) | — | kernel services (no INF) |
| UsbHost.efi (UEFI boot app: USB, PCIe0, ADSP start, ACPI patches) | 2026-12-05 | `\EFI\nx\` on the ESP |

Full engineering detail: [`PLAN.md`](../PLAN.md) (dated log) and the per-driver `RESULTS.md` / `TEST.md` under `ui/`.
