# Known issues (2026-12-27)

## Open

**Graphics: phone resets or a torn picture on a new install.**
Windows moves interrupts between cores, and the hypervisor cannot take that. `tools/win/phone/graphics_install.ps1` locks the routing
(`lockirq.ps1`). If you install by hand, do not skip it.

**Graphics: what is not there.**
- Direct3D 8/9 and 12 are not system-wide; they need the per-game shortcut.
- Direct3D 12 tests that still fail: ExecuteIndirect state changes, view instancing, coverage mask, border colours, and some rarer ones.
- A single GPU job is stopped after 2-3 seconds.
- Superposition's launcher crashes on GPUs it does not know; the benchmark itself runs.
- Keep an eye on the battery in long 3D tests. The phone froze once with the battery at 1 %.

**The battery gets warm under 3D load.**
44-45 °C was measured in FurMark. The GPU then slows down.

**One crash in the storage driver (bugcheck 0x133).** Seen once, cause unknown.

**Wi-Fi is off for one start after a crash.** Restart once more.

**Wi-Fi 5 GHz deaf.**
Scans only ever see 2.4 GHz networks. The firmware's 5 GHz phy never gets its calibration loaded for scan channel
switches. Six rounds of experiments are documented in `ui/wifi5g/`.
- Do **not** set the `W5*` switches in the nxpeach registry parameters unless you are debugging. Some combinations
  hang the firmware init, and the hang also breaks the next warm boot (Wi-Fi, ADSP and battery are all gone until
  another reboot).

**USB hubs.**
Fixed 2026-12-28 with `nxucm` 0.1.8 plus USB power saving off (POST-INSTALL step 4). Not checked: a restart with exactly this
driver version, how much battery standby uses with the USB controller awake, and other hubs than one (05E3:0610 / 05E3:0626).
If a hub does not show up, unplug it and plug it in again once.

**USB link drops.**
The phone sometimes sees a bus reset the PC never sent and goes unconfigured. `nxlinkpc` detects this and cycles the
hub port, but only when it runs elevated (`tools/nxlink/pc/install-elevated.ps1`).
- Suspect: DWC3 USB2 PHY suspend. `ui/usbreset/nxusbq` is an experimental filter for it. It is not installed and not
  tested.

**nxlink tunnel jams after an aborted ssh.**
Fix: `Restart-Service nxlink` on the phone.

**Intermittent Wi-Fi start failure.**
The IPCR channel START times out on some boots. `nxpeach` retries twice with a SoC reset. If Wi-Fi is still missing,
reboot.

**No Wi-Fi/battery after a bad boot.**
`autoarm.ps1` re-arms the one-shot PCIe/ADSP flags on the ESP after each boot that came up healthy. After 3 failed
boots in a row it stops, so the phone cannot loop. To recover, re-arm by hand with `ui/wifi/phone/peachparams.ps1`, or
create the ESP flags from Android.

**Bluetooth hands-free (SCO) calls.**
The link comes up, but there is no audio.

**USB 3 in one orientation only.**
Flip the plug if a USB 3 device only shows up as USB 2, or not at all.

**Boot with Wi-Fi deliberately off once lost sshd on all paths.**
Not reproduced. A restart fixed it.

**Automatic install (`build_win_vhdx.ps1 -Package`) has not been run on a phone yet.**
It was built and its contents checked on the PC. If the first boot does not end with touch and Wi-Fi after the
automatic restart, read `C:\peach-stage1\setup\firstboot.log` and finish with POST-INSTALL.

**Building the image on a 26100 x64 PC.**
`bcdboot` fails to create the BCD store (c0000035); the build script falls back to `bcdedit`. Offline DISM and
`reg load` cannot open the 26300 image's registry hives. That is why every registry change happens on the phone in
`firstboot.ps1`, not offline.

**Speakers: possible tiny gaps.** In 13 minutes of video, 17 of 78,719 pieces of sound (10 ms each) were refilled late (nxaudio 0.1.1).
Nobody has reported hearing it. The count is written to `C:\Windows\Temp\nxaudio.log` when the sound stops.

## Fixed (for reference)

**Speakers muffled and quiet (fixed 2026-12-27, nxaudio 0.2.0).** The first version sent uncorrected sound to both speakers.

**Freeze with the screen off (fixed 2026-12-27).** Windows put the whole chip into its deepest idle state, and no timer woke it from that.
The ACPI table in `install/acpi` now switches off the idle states for whole clusters and the whole chip (`tools/patches/lpi_off.py`);
each core still has its own. Tested: 12 minutes in standby, then woken with the power button, with sound, touch, Wi-Fi and graphics
working afterwards. Longer standby has not been tested yet.
- Screen keeps its last picture in standby, or touch needs 3-5 seconds after waking: you have the first upload of release 2026.12.27.
  Download both zips again (display driver 2.361.2242, touch driver 0.33.0.0 or newer).
- Needs the table from 2026-12-27 or newer (POST-INSTALL step 2). With an older one, keep the screen timeout at *Never*.
- In standby Windows pauses programs, so remote access takes several seconds to answer. That is normal.
- Battery drain in standby has not been measured. The change costs about 0.1 W at idle.

**The ACPI table was stored in the wrong format (fixed 2026-12-27).** `acpiov.ps1`, and so the automatic install, left out a 16-byte
header that Windows expects. Without the table there is no touch and no USB-C role switching. Use the current script.

**Vol-Down at the picker started Windows without Wi-Fi, ADSP and fan (2026-12-26).**
The picker asked the UEFI for Linux instead of its menu. With no Linux installed, the UEFI fell back to
`\EFI\BOOT\BOOTAA64.EFI` (plain Windows) and `UsbHost.efi` never ran. If you built your `boot_a` image before this fix,
rebuild the picker and the image. A correct start shows a 5-second Windows countdown, then waits about 30 seconds.

- Touch input stopped after ~7 minutes, and an interrupt storm kept the prime cores boosted. Cause: Windows interrupt
  steering under Gunyah. Fixed by pinning the IRQ to CPU0 in `nxtouch.inf`. The USB controller IRQs are pinned the same
  way.
- Idle heat: the touch driver busy-polled. Fixed in nxtouch 0.32.2 (50 Hz idle scan, no 1 ms timer).
- Bluetooth was stuck at 115200 baud. Fixed in nxbt 0.1.38: 3.2 Mbaud through the peripheral-core baud packet.
- Bluetooth chip went mute after a driver restart. Fixed: BT_EN power cycle at each driver start.
- WiFiCx bugcheck 0x19E on load, MAC mismatch after reboot, Wi-Fi not reconnecting. Fixed in nxwifi 0.1.1–0.1.7 and
  the `nx-wifi-keep` task.
- Taskbar battery icon missing; "charging" shown while unplugged. Fixed in nxbatt 0.3.2–0.3.4.
- Crashes parked on the BSOD forever. Fixed: AutoReboot plus `nxwdt`.

## Hard "don't"s (they crashed the phone during development)

- Reading the GIC distributor/redistributor (GICD/GICR) or sweeping TLMM pins from a Windows driver. Gunyah owns
  them, and the phone drops into memory-dump mode.
- Touching the GIC ITS. It raises an SError from EL1 under Gunyah.
- `pnputil /restart-device` on USB controller devices while a link is open.
- Uninstalling nxpeach with `pnputil /delete-driver`. This wipes `Services\nxpeach\Parameters`. Restore them with
  `ui/wifi/phone/peachparams.ps1`.
