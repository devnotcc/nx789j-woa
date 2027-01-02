# Known issues (2027-01-02)

## Open

**The phone switches itself off in standby (older installations).**
After about 5 % of battery lost in standby, Windows hibernates by itself. On this phone that is a power-off, and the next start may hang with noise
at the top of the screen (hold the power button until it restarts). Switch hibernation off once, as administrator: `powercfg /h off`.
`power_install.ps1` and new automatic installs do it.

**Automatic sign-in stops after 42 days (older installations).**
Windows lets local passwords expire after 42 days, also a blank one, and then refuses the automatic sign-in. For the account from this guide (`nx`), as administrator:
`Set-LocalUser -Name nx -PasswordNeverExpires $true`. New automatic installs do it. If you use another account, put in its name.

**Standby still costs more than under Android.** The processor cores sleep, but the chip as a whole never reaches its deepest sleep.
See [STATUS](STATUS.md) for the numbers. `WlanIdlePs` = 0 under `Services\nxpeach\Parameters` switches the new Wi-Fi saving off if it makes trouble.

**Touch saw no finger after one start.** This happened once on the development phone, with a power-saving version of the touch driver that is not in the
release. The cause is not known. A restart fixed it.

**The first start of a game can be slow after a graphics update.** When the Vulkan driver in the package is new, or its file only has a new date, games prepare all
their shaders again: about 3.5 minutes at full processor load in Counter-Strike 2. Later starts are normal.

**Graphics: phone resets or a torn picture on a new install.**
Windows moves interrupts between cores, and the hypervisor cannot take that. `tools/win/phone/graphics_install.ps1` locks the routing
(`lockirq.ps1`). If you install by hand, do not skip it.

**Graphics: what is not there.**
- Direct3D 8 and 12 are not system-wide; they need the per-game shortcut.
- Direct3D 12 tests that still fail: ExecuteIndirect state changes, view instancing, coverage mask, border colours, and some rarer ones.
- A single GPU job is stopped after 2-3 seconds.
- Superposition's launcher crashes on GPUs it does not know; the benchmark itself runs.
- Keep an eye on the battery in long 3D tests. The phone froze once with the battery at 1 %.

**The GPU stops for about 0.4 seconds now and then under full load.**
Seen in Counter-Strike: Global Offensive at maximum settings, about once in 15 minutes with nxgpu 7.33. The driver notices, starts the GPU
again and repeats the job, so the game goes on. Before 7.32 it happened every 1-3 minutes and ended the game. The cause of the rest is not known.

**Counter-Strike 2.**
- It stood still for 50 seconds once on 2026-12-29, before that day's fixes. Cause unknown, not seen again since.
- When Windows itself runs out of RAM the game can still stall for 12-20 seconds. This was only seen with a second program filling the memory on purpose.
- Its Direct3D 11 log says that two compute shaders (`bloom_cs`, `mboit_mixed_upsample`) could not be made. The picture looks right without them.
- Vulkan (`-vulkan -allow_third_party_software`) worked on the morning of 2026-12-29. The game has not been tried in Vulkan again with the files of that evening.

**The phone gets hot in games: use a cooler.**
Since 2026-12-30 the drivers hold back much later than before, for more speed. The GPU slows down when the chip reaches 110 °C (before: 90 °C),
which is where the phone's Android kernel does it too. A hot battery slows it down from 60 °C (before: 46 °C, which is what RedMagic's own software
uses). Without extra cooling Counter-Strike 2 took the battery to about 58 °C in 5-6 minutes; that is hard on a battery. Every test so far was
stopped at 58 °C, so longer sessions at full heat are not tested.
- For the old chip limit set `HeatLimit` (DWORD, decimal, in 0.1 °C) to 900 under `HKLM\SYSTEM\CurrentControlSet\Services\nxgpu` and restart.
  The battery limit has no setting. `-FullSpeed` off (900 MHz, the default) also helps.
- The battery limit needs `nxtemp` (POST-INSTALL step 7). `graphics_install.ps1` stops without it.

**Counter-Strike: Global Offensive closed once** without an error message while a measuring tool (`gpu/prof/x86samp.c`) was attached to it. The same
scene ran without the tool afterwards.

**Wi-Fi is off after a crash.** The phone now notices this about 10 seconds after the start, says so and restarts once by itself (`autoarm.ps1`
of 2026-12-28). Wi-Fi is back after about 3 minutes in all. With the older script, restart once more by hand.

**Wi-Fi limits.**
- Only WPA2 with a password, up to Wi-Fi 5. Radar (DFS) channels are never used, so a router that sits on one is only found at 2.4 GHz.
- 5 GHz was tested with one router and good signal. Weak signal, walking around and long standby are not tested.
- If 5 GHz misbehaves on your network, stay on 2.4 GHz: set the DWORD `Wlan24Only` to 1 under
  `HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters` and restart.
- Do **not** set the `W5*` switches there. Some combinations hang the firmware start, and the hang also breaks the next warm boot (Wi-Fi, ADSP
  and battery are all gone until another reboot).

**USB hubs.**
Fixed 2026-12-28 with `nxucm` 0.1.8 plus USB power saving off (POST-INSTALL step 4). Tested through a
restart. Not checked: how much battery standby uses with the USB controller awake, and other hubs than one (05E3:0610 / 05E3:0626).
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

**Bluetooth headsets.**
- Tested with one headset. Not tested: a call with a real call program, long calls, the buttons on the headset, old headsets that only know the narrow
  8 kHz call sound, two headsets at once.
- Windows keeps separate volumes for music and for calls.
- Nothing connects? Look in Settings > Bluetooth & devices whether Bluetooth is on. After one test update it was off, and it did not happen again
  in two repeats. Installations with the older guide also had the setting `Mode 1`, which never starts the radio; `radio_install.ps1` corrects that.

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

**Microphone: new, few tests (nxaudio 0.3.1).** One built-in microphone, no noise reduction, no echo cancelling: in a call on the speaker the
other side may hear itself. Not tested: recording after standby, long recordings, calls. Too quiet or too loud: set `MicVol` (DWORD, dB, 24 is the
default, 30 the most) under `HKLM\SYSTEM\CurrentControlSet\Services\nxaudio\Parameters`; it counts from the next recording. `Mic` = 0 and a
restart take the microphone away. While something records, the driver switches on two supplies of the codec (1.2 V and 3.296 V, as Android does).

## Fixed (for reference)

**The crash recovery gave a shutdown only 75 seconds (changed 2027-01-02, nxwdt 1.4).** `nxwdt` stops a shutdown that hangs, counted from the moment Windows tells
drivers and services to end. For a large Windows update that could be too short. It never happened here, but an update that is cut off can damage Windows. The limit is
10 minutes now. Older installations get the same with one command, as administrator, and a restart (no new driver needed):
`Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxwdt\Parameters StopMs 600000 -Type DWord`

**Window pictures of Direct3D 10/11 games were stored uncompressed (changed 2027-01-01).** They now use the graphics chip's own compressed format, so the game's
copy for Windows and the composing of the desktop cost less: Counter-Strike 2 went from 85.2 to about 88.5 fps. If a window shows wrong pictures, create an empty file
`C:\ProgramData\nxd3d\linear.on` and restart the program: that brings the old way back. Please open an issue then.

**Wi-Fi used the most power when it was not connected (fixed 2026-12-31, nxpeach 0.30).** Windows disconnects Wi-Fi after 10-20 minutes of standby. The driver never
told the chip that it may sleep then, so it kept listening. One firmware setting (`WMI_PDEV_PARAM_IDLE_PS_CONFIG`) took standby from 702 to 444 mW, switched on
and off every 3 minutes for a night.

**Storage stopped answering when the phone was hot (fixed 2026-12-30).** Windows' storage driver asks for the training of the fast link only at
"gear 4". This phone's storage runs at gear 5, so the link stayed untrained: fine while cool, but silent for 30 seconds and longer, or for good,
at about 107 °C. The new driver `nxufs` trains it at every start and after every reset of the storage controller. Afterwards 84 GB were read in
45 s at 107-110 °C without a pause. The single storage crash of 2026-12-27 (bugcheck 0x133) probably had the same cause.
**Everybody needs this one**, also without the graphics driver.

**32-bit games were slow (fixed 2026-12-30).** Windows translates x86 programs. A translated program needs 146 ns for each write to uncached
(write-combined) memory, native code 0.2 ns, and our Vulkan driver wrote all its commands there. 32-bit programs now use cached memory for that:
the same scene in Counter-Strike: Global Offensive went from 63 to 124 fps.

**Counter-Strike: Global Offensive flickered (fixed 2026-12-29).** The game started on its next picture in the memory Windows was still about to
show, so many pictures had only sky. The game now draws into a picture of its own, copied over in one step at the end. Recorded on the panel:
up to 330 bad pictures in 15 s before, 0 of 1392 after. `gpu/tests/seq.py` judges such a recording (`Seq`=1 under `Services\nxdisp\Parameters`).

**Counter-Strike 2 crashed or stood still (fixed 2026-12-29).** When graphics memory was refused, Turnip and DXVK went on with an empty result.
Both now cope, and the kernel driver keeps a small reserve for them. The 15-second standstills came from throwing the whole game out of
RAM at every refusal. Changing the resolution could also crash it, and with Vulkan it handed over more work at once than the driver allowed.

**Some windowed Direct3D 10/11 programs did not start (fixed 2026-12-29).** Those with the old copying swap chain lost the device at
their first picture.

**Wi-Fi off after a few restarts with a network cable (fixed 2026-12-29).** Windows leaves Wi-Fi idle while a cable is in; `autoarm.ps1`
counted that as a failed start. Copy the current one to `C:\peach-stage1\`.

**Lower resolutions had black bars (fixed 2026-12-28).** The driver did not pass on that Windows wanted the picture stretched. It now
fills the screen. To keep the shape instead, set `KeepShape` (DWORD) to 1 under `Services\nxdisp\Parameters`.

**Two quick restarts switched the graphics driver off (fixed 2026-12-28).** It counted them as failed starts. An orderly restart no longer counts.

**Direct3D 9 only worked game by game (fixed 2026-12-29).** Windows' own Direct3D 9 now uses the graphics chip in 32-bit and 64-bit
programs. "Your graphics hardware does not support all features" in Counter-Strike: see the launch options in
[POST-INSTALL](POST-INSTALL.md).

**Counter-Strike: Global Offensive did not start, crashed in a match and dropped to 1-2 fps (fixed 2026-12-28).** `game.ps1` now also
serves games that load Direct3D from their `bin` folder. DXVK wrote past the end of small textures that live in the game's own memory.
32-bit games ran out of addresses because every graphics buffer took some. Getting graphics memory could take 3 seconds.

**Speakers muffled and quiet (fixed 2026-12-27, nxaudio 0.2.0).** The first version sent uncorrected sound to both speakers.

**Freeze with the screen off (fixed 2026-12-27).** Windows put the whole chip into its deepest idle state, and no timer woke it from that.
The ACPI table in `install/acpi` now switches off the idle states for whole clusters and the whole chip (`tools/patches/lpi_off.py`);
each core still has its own. Tested: 12 minutes in standby, then woken with the power button, with sound, touch, Wi-Fi and graphics
working afterwards. Later almost 9 hours in one go, see STATUS.
- Screen keeps its last picture in standby, or touch needs 3-5 seconds after waking: you have the first upload of release 2026.12.27.
  Download both zips again (display driver 2.361.2242, touch driver 0.33.0.0 or newer).
- Needs the table from 2026-12-27 or newer (POST-INSTALL step 2). With an older one, keep the screen timeout at *Never*.
- In standby Windows pauses programs, so remote access takes several seconds to answer. That is normal.
- The change costs about 0.1 W at idle.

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
- Wi-Fi 5 GHz heard nothing. The chip's receiver is almost deaf until a first normal connection has been made since the start. nxpeach 0.28 makes a short
  hidden one at 2.4 GHz first.
- Wi-Fi adapter shown as failed after some hours (event 5002). Windows asked to change the access point and never got an answer. Fixed in nxwifi 0.3.1.
- Bluetooth: no call sound and no headset microphone. Fixed with nxbt 0.1.45 and the new driver nxhfp.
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
