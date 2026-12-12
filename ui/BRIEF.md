# Round UI-1: Windows Wi-Fi UI + battery / power-mode UI on the NX789J (Windows 11 ARM64, SM8750)

Two independent parts. Do **Part A first**, then Part B. Each part ends with its own `done` file.

## Rules (hard)
- Write ONLY inside `C:\zte\woa-redmagic\ui\` (make `ui\wifi\` and `ui\power\`). Read anything under
  `C:\zte\woa-redmagic\`; modify nothing outside `ui\` (copy files you want to change, e.g. `..\wifi\drv\nxpeach.c`
  -> `ui\wifi\nxpeach.c`).
- Do NOT connect to, flash, reboot or write to the phone (no adb, fastboot, EDL, SSH, no network access to it).
  The owner's other agent builds, signs, installs and tests everything you write and reports back.
- Never touch firmware partitions, boot images, UEFI, the ESP or anything that is not a Windows driver/app/script.
- No account sign-ups, purchases, publishing or uploads. Firmware under `..\wifi\fw\` is proprietary.
- Never write the user's Wi-Fi SSID/passphrase/PMK/BSSIDs into any file you create.
- Toolchain: ARM64 kernel drivers are built in WSL with clang-19 + lld-link against the NuGet WDK/SDK in
  `..\sdk\pkg` (see `..\drivers\build.sh`, `..\adsp\nxbatt\build.sh`, `..\wifi\drv\build.sh`; needs
  `..\drivers\loadcfg.c`). Today everything is WDM/NDIS; if you need KMDF / NetAdapterCx / WiFiCx, find the libs
  in `..\sdk\pkg` (headers exist: `wdk\c\Include\10.0.26100.0\km\dot11wificxintf.h`,
  `km\netcx\kmdf\adapter\2.x\netadaptercx.h`) and extend a build script inside `ui\`. User-mode helpers may be
  C/C++ (clang, arm64) or PowerShell. Signing is done by the owner (`..\drivers\sign.ps1`, test signing is on).
- Work like the previous rounds: small, testable steps; a `TEST.md` runbook per part that the owner can follow
  exactly (install, what to check, how to roll back to today's state); registry/debug counters so a failed run
  can be diagnosed from a remote shell (no screen access for the agent; the user can look at the screen).

## Current state (verified on the phone 2026-12-05)
- Windows 11 ARM64 boots natively, remote shell over SSH (PowerShell). Test signing on.
- **Wi-Fi works but only as a wired-looking adapter.** Two drivers:
  - `..\wifi\drv\nxpeach.c` (+ `.h`, `.inf`): PCI function driver for the Qualcomm "Peach" chip
    (`PCI\VEN_17CB&DEV_110E`), does everything in-kernel: MHI/QMI/WMI bring-up, scan, WPA2-PSK connect incl. the
    4-way handshake and GTK (keys in the driver), HTT data path, reconnect. SSID/passphrase come from its registry
    `Parameters` today. 2.4 GHz only (5 GHz RX is deaf, separate problem - out of scope). History: `..\PLAN.md`,
    `..\wifi\drv\PLAN.md`, `DATA-PATH.md`, `TEST.md`.
  - `..\wifi\nxwlan\nxwlan.c` (+ `.inf`): NDIS 6.30 **virtual Ethernet** miniport (`ROOT\NET\0000`, *MediaType
    802.3, NCF_VIRTUAL) that talks to nxpeach through `..\wifi\nxlink.h` (callback object rendezvous, Ethernet II
    frames).
  - Result: `Get-NetAdapter` shows "NX Wi-Fi", MediaType 802.3, Up 72 Mbps; `WlanSvc` is stopped ("Wireless
    AutoConfig Service is not running"); no Wi-Fi tile in Quick Settings, no Wi-Fi page in Settings.
- **Battery:** `..\adsp\nxbatt\nxbatt.c` (WDM, `root\nxbatt`, Class=Battery, battc miniclass) gets real data from
  the ADSP (pmic_glink battmgr over SMEM/GLINK) and publishes it under `Services\nxbatt\Parameters`.
  `Win32_Battery` = "NX789J Battery", 100 %; `GetSystemPowerStatus` = AC 1, BatteryFlag 1, 100 %. Capabilities =
  `BATTERY_SYSTEM_BATTERY`; PowerState from battmgr status (charging / discharging / on line). FADT PreferredPMProfile
  = 8 (tablet). `powercfg /a`: S0 Low Power Idle (Modern Standby) available. The user reports that the **taskbar
  battery icon / Quick Settings battery and the Settings > Power & battery page do not show the battery percentage
  and charging state** (confirm what Windows needs and why it does not show).
- **CPU performance:** `..\drivers\nxclk\nxclk.c` is our own CPU frequency governor (SCMI perf via CPUCP),
  registry `Services\nxclk`: `Mode` 0 fixed / 1 auto / 2 performance, `MinLevel0/1`, `MaxLevel0/1` (0-15),
  `Headroom`, `Eco` (1 = 90 C thermal cap). It re-reads the registry every second. Windows itself has no perf
  states on this platform (Kernel-Processor-Power: "Performance state type: None"). Active power scheme Balanced,
  no power-mode overlay set.

## Part A: real Wi-Fi in Windows (Quick Settings Wi-Fi tile + Settings > Network & internet > Wi-Fi)
Goal: Windows sees a real WLAN adapter: WlanSvc runs, the user picks a network from the Wi-Fi list, enters the
password in the normal Windows UI, connects/disconnects, sees signal bars, and it reconnects automatically after a
reboot. Same 2.4 GHz chip path underneath.
1. Choose the Windows driver model (WiFiCx on top of NetAdapterCx is the current Windows 11 model; WDI or a native
   802.11 miniport only if WiFiCx is impossible with our toolchain) and justify it in `ui\wifi\DESIGN.md`.
2. Map the WiFiCx (or chosen model) commands onto what nxpeach already does: capabilities, scan + BSS list,
   connect (SSID/BSSID/auth/cipher), 4-way handshake (keep it in nxpeach as an offload if the model allows it,
   otherwise pass EAPOL frames to the OS supplicant), disconnect, link quality/RSSI, statistics, data path.
   Prefer reusing nxpeach unchanged behind an extended `nxlink` interface (version 2) over rewriting it.
3. Implement it (`ui\wifi\`), keep the old nxwlan path as the rollback, write `ui\wifi\TEST.md`.
4. Create `ui\done-wifi` last (also if blocked: write what blocks you in it).

## Part B: battery % + charging state + power mode in the Windows UI
1. Make the taskbar battery icon, the Quick Settings battery and Settings > System > Power & battery show the real
   percentage, charging/discharging/plugged-in state and time estimate. Find out exactly what the shell needs
   (battery device properties, ACPI / FADT / power capabilities, `GUID_DEVICE_BATTERY` interface, PnP
   enumeration under ACPI instead of root, `_BIX`/`_BST`-like info, etc.) and fix it in a copy of nxbatt
   (`ui\power\nxbatt\`) or with whatever else is required that you can deliver as a Windows-side change.
2. Make the Windows **Power mode** setting (Best power efficiency / Balanced / Best performance, Settings > Power &
   battery and the Quick Settings slider if present) work and drive our CPU governor: e.g. eco = low max levels +
   `Eco` 1, balanced = today's auto, performance = `Mode` 2 / max clocks. Implement it in a copy of nxclk
   (`ui\power\nxclk\`) via power setting callbacks (e.g. energy-performance preference / overlay / personality)
   or a small service - your call, justify it in `ui\power\DESIGN.md`. Keep Qualcomm's firmware as the thermal
   limiter (no Windows-side throttling unless `Eco` is set).
3. `ui\power\TEST.md`, then create `ui\done-power` last.
