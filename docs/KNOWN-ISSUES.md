# Known issues (2026-12-11)

## Open

**Modern Standby freeze. Most important.**
After a few minutes with the screen off, the phone stops responding on every path: Wi-Fi, USB link, power button.
A short screen off/on works. Unplugged tests fail too, so it is a phone-side problem, not USB or the PC.
- Leading theory: all cores reach the deepest idle state under the Gunyah hypervisor and the wake timer never fires.
  `nxkeys` polls the power button on a timer instead of an interrupt, so a press is never seen.
- **Workaround:** never let it enter standby. Set "When plugged in / on battery, turn off my screen after" and "make
  my device sleep after" to *Never*, or run `powercfg /change standby-timeout-ac 0` and
  `powercfg /change standby-timeout-dc 0`.
- If it happens: hold Power until the phone restarts.

**Wi-Fi 5 GHz deaf.**
Scans only ever see 2.4 GHz networks. The firmware's 5 GHz phy never gets its calibration loaded for scan channel
switches. Six rounds of experiments are documented in `ui/wifi5g/`.
- Do **not** set the `W5*` switches in the nxpeach registry parameters unless you are debugging. Some combinations
  hang the firmware init, and the hang also breaks the next warm boot (Wi-Fi, ADSP and battery are all gone until
  another reboot).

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

## Fixed (for reference)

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
