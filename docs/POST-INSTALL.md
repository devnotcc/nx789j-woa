# Post-install: drivers and helper tasks (on the phone, under Windows)

> **If you built the image with `build_win_vhdx.ps1 -Package`, all of this already happened automatically** (see
> INSTALL step 7), **except graphics, speakers and the motion sensor (steps 9 to 11)**, which you always add by hand. This page is the manual path, and
> the reference for what `firstboot.ps1` does.
>
> The steps below are the ones used on the development phone, in the order that works. They were run one by one over
> SSH during development. **They have never been run as a single fresh-install pass**, so read each script before you
> run it. Run everything from an **elevated** PowerShell with `-ExecutionPolicy Bypass`.

You need the separately powered, non-PD USB 2.0 hub with keyboard and mouse from INSTALL's requirements (touch only works after step 3), plus a way to copy files to the phone:
a USB stick, or the network once Wi-Fi is up.

## 0. Prepare

1. Copy the release zip (`nx789j-woa-drivers-*.zip`) and this repo to the phone, e.g. to `C:\nx`.
2. Make the staging folder all the scripts expect: `C:\peach-stage1\`. Put in it:
   - `fw\`: the Wi-Fi firmware set from your `modem_a` (see INSTALL step 2)
   - `bt\`: `brhbtfw20.tlv` + `brhbtnv20.*` from your `bluetooth_a`
   - `nxwlan\devcon.exe`: `devcon` from the WDK (Tools\arm64). The scripts use it to create the root-enumerated
     devices.
3. Trust the test certificate (the drivers are signed with it):
   ```powershell
   certutil -addstore Root C:\nx\cert\NX789J-Test.cer
   certutil -addstore TrustedPublisher C:\nx\cert\NX789J-Test.cer
   ```
   The BCD made by `build_win_vhdx.ps1` already has test-signing on (`bcdedit /set testsigning on`).
4. **Keep the screen on and disable standby** until step 2 is done (without that ACPI table the phone freezes with the screen off):
   ```powershell
   powercfg /change monitor-timeout-ac 0
   powercfg /change monitor-timeout-dc 0
   powercfg /change standby-timeout-ac 0
   powercfg /change standby-timeout-dc 0
   ```

## 1. Crash recovery first

`tools/win/phone/crashsetup.ps1`. Copy `services\nxwdt.sys` to `C:\peach-stage1\nxwdt.sys` first. The script:
- installs `nxwdt` (bugcheck → reset, Gunyah watchdog)
- sets AutoReboot and small dumps
- turns off Automatic Repair, which you cannot click through without touch

## 2. ACPI table (touch device + USB-C connector)

The touch controller (`ACPI\NXTS0001`) and the USB-C connector (`ACPI\NXUC0001`) are not in the DSDT that the UEFI
build ships. Load `install/acpi/dsdt_nx789j.aml` as a test-signing DSDT override:
```powershell
C:\nx\tools\win\phone\acpiov.ps1 -Aml C:\nx\install\acpi\dsdt_nx789j.aml
```
Reboot. Undo with `acpiov.ps1 -Remove`. The source is `install/acpi/dsdt_nx789j.dsl`. It is a disassembly of the
build's DSDT plus `\_SB.NXTS`, `\_SB.UCSI` and `URSE=1`. If your UEFI build differs, merge
`ui/touch/dsdt_nxtouch.dsl` and the UCSI device into your own DSDT instead of using this file.

## 3. Touch + keys

```powershell
pnputil /add-driver C:\nx\drivers\nxtouch\nxtouch.inf /install
New-Item HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters -Force | Out-Null
Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters Arm 2 -Type DWord
```
`Arm`: 0 = off, 1 = one boot, 2 = persistent. A failsafe counter disarms the driver after 2 boots that fail to start
touch. Start with `Arm 1` if you want to be careful. Everything else runs on code defaults.

Keys (power/volume):
```powershell
C:\peach-stage1\nxwlan\devcon.exe install C:\nx\drivers\nxkeys\nxkeys.inf root\nxkeys
```

## 4. Battery, charging, USB-C roles

1. Make sure `\EFI\nx\adsp` exists on the ESP (INSTALL step 4). It makes the boot app start the ADSP at every boot.
   ```powershell
   mountvol S: /s; Get-ChildItem S:\EFI\nx; mountvol S: /d
   ```
2. Battery driver: copy `drivers\nxbatt` to `C:\peach-stage1\nxbatt` and run `tools/win/phone/nxbatt_install.ps1`.
   This uses `Arm 1`. Set `Arm` to `2` under `Services\nxbatt\Parameters` once it works.
3. USB-C connector manager:
   ```powershell
   pnputil /add-driver C:\nx\drivers\nxucm\nxucm.inf /install
   $k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxucm\Parameters'
   if (!(Test-Path $k)) { New-Item $k -Force | Out-Null }
   Set-ItemProperty $k RptHost 1 -Type DWord
   C:\nx\ui\usbc\usbnosleep.ps1
   ```
   `RptHost 1` makes the driver restart the USB 2 signal booster after every unplug and set it up the way Android does. For
   that it writes six registers of one power chip (PMIH010x, peripheral 0xFD), only if they hold the expected values. They are
   not permanent: `RptHost 0` and a full power-off undo it. Without it hubs drop out or show up as "Unknown USB Device".
   `usbnosleep.ps1` turns off USB power saving, because plugging something in does not wake the sleeping controller. Run it as
   administrator with the hub plugged in, then restart. `usbnosleep.ps1 -Undo` puts it back.
   Host/device role then follows what is plugged in. The role is applied through
   `Enum\ACPI\QCOM0C8B\0\Device Parameters\RoleSwitchMode` (1 = host, 2 = function).
4. `C:\peach-stage1\adsp.enabled` (an empty file) tells `autoarm.ps1` to keep re-asserting the ADSP flags.

## 5. Wi-Fi

**Updating from an older release?** Run `C:\nx\tools\win\phone\radio_install.ps1` as administrator on the phone itself (Wi-Fi drops while it works), then
restart. It updates Wi-Fi and Bluetooth, and you can skip steps 5 and 6. The rest of this step is for a first installation.

The Wi-Fi chip's PCIe link and its interrupt/DMA setup are done by the boot app, but only when the one-shot flags
`\EFI\nx\pcie-once` and `peach-v2m-once` are on the ESP. `autoarm.ps1` re-arms them after every healthy boot.

1. Driver for the PCI device, then the parameters (a `pnputil /delete-driver` wipes them, so re-run this after any
   reinstall):
   ```powershell
   pnputil /add-driver C:\nx\drivers\nxpeach\nxpeach.inf /install
   C:\nx\ui\wifi\phone\peachparams.ps1 -Mode 11 -WlanArm 2
   ```
   `peachparams.ps1` refuses to run if `fw\amss20.bin` does not match the hash it expects. It also calls
   `C:\peach-stage1\v2m_boot.ps1` (copy `tools\win\v2m_boot.ps1` there) to arm the ESP flags.
2. WiFiCx front end (native Windows Wi-Fi UI):
   ```powershell
   C:\peach-stage1\nxwlan\devcon.exe install C:\nx\drivers\nxwifi\nxwifi.inf root\nxwifi
   New-Item HKLM:\SYSTEM\CurrentControlSet\Services\nxwifi\Parameters -Force | Out-Null
   Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxwifi\Parameters Arm 2 -Type DWord
   ```
3. Boot tasks. Copy the scripts from `ui/wifi/phone` to `C:\peach-stage1\`, then:
   - `tools/win/phone/autoarm_install.ps1`: task `nx-wifi-autoarm`, re-arms the flags each healthy boot (max 3 failed
     boots in a row, then it stops)
   - `ui/wifi/phone/wifikeep_install.ps1`: task `nx-wifi-keep`, reconnects when WlanSvc gives up
   - optionally `ui/wifi/phone/wlanguard_install.ps1`: falls back if a trial boot gets no network
4. Reboot. Connect from the normal Windows network flyout. WPA2 with a password only. If your router has 2.4 and 5 GHz under one name,
   the driver picks 5 GHz by itself when the signal is good; the first connection after a start takes a second longer for that.

Never create `peach-msi-once` or `peach-imsi-once` on the ESP, and leave every `W5*` switch at 0. See
[KNOWN-ISSUES](KNOWN-ISSUES.md).

## 6. Bluetooth

```powershell
C:\nx\tools\win\phone\radio_install.ps1 -NoWifi
```
It installs `nxbt` (the radio) and `nxhfp` (headset microphone and calls). Restart afterwards. Bluetooth then appears in Settings, where you pair a headset
as usual. It shows up as one output and one microphone, and Windows switches to call sound by itself while a program uses the microphone.

## 7. Storage link, CPU scaling and fan

```powershell
C:\nx\tools\win\phone\nxufs_install.ps1
Copy-Item C:\nx\services\nxclk.sys, C:\nx\services\nxtemp.sys C:\Windows\System32\drivers\
sc.exe create nxclk type= kernel start= auto binPath= System32\drivers\nxclk.sys
sc.exe create nxtemp type= kernel start= auto binPath= System32\drivers\nxtemp.sys
```
`nxufs` sets up the fast storage link; without it the storage can stop answering when the phone is hot. It should report `link state 1`.
`nxtemp` also gives the graphics driver the battery temperature, so graphics needs it.
`nxclk` follows the Windows power mode (best power efficiency / balanced / best performance). `Eco=1` under its
Parameters key adds a 90 °C step limiter. By default, thermal limiting is left to Qualcomm's firmware.

## 8. Remote access (optional)

- **OpenSSH server:** `tools/win/nxssh.ps1`. Put your own public key in it first.
- **USB cable link to a PC.** On the phone, run `tools/win/phone/usbfncfg.ps1`, then `tools/nxlink/phone/install.ps1`
  (compiles and installs the `nxlink` service). On the PC, run `pc\nxlinkpc.exe`, ideally through
  `tools/nxlink/pc/install-elevated.ps1` so it can recover dropped links. Then `ssh -p 2222 nx@127.0.0.1` reaches the
  phone. The PC side needs no driver (WinUSB through MS OS descriptors).
- **Wi-Fi:** plain SSH to the phone's IP (`PHONE_IP` in the scripts), or Tailscale.

## 9. Graphics (Adreno 830)

New, and so far only run on the development phone. Do steps 1 and 8 first, so that a bad start can be repaired from a PC.

1. Copy the four GPU firmware files from **your own** phone's Android (`/vendor/firmware/`) to `C:\peach-stage1\gpufw\`:
   `gen80000_gmu.bin`, `gen80000_sqe.fw`, `gen80000_aqe.fw`, `gen80000_zap.mbn`. From a PC with root on the phone:
   ```powershell
   adb shell "su -c 'cp /vendor/firmware/gen80000_* /sdcard/'"
   adb pull /sdcard/gen80000_gmu.bin
   ```
   and the same `adb pull` for the other three. The driver only knows the versions from the development phone's stock firmware and refuses others.
2. Unzip `nx789j-woa-graphics-*.zip` to `C:\nx\graphics`, then:
   ```powershell
   C:\nx\tools\win\phone\graphics_install.ps1
   ```
   Games make the phone hot, see [KNOWN-ISSUES](KNOWN-ISSUES.md). A cooler is a good idea.
   The script locks the interrupt routing, installs `nxufs`, `nxgpu`, Vulkan and `nxdisp`, and limits the GPU to 900 MHz. `-FullSpeed` allows
   1200 MHz. Use that only on a 10S Pro; the 10 Pro is made for 1100 MHz (set `MaxSpeed` to 14 under `Services\nxgpu` by hand).
3. Restart. You should get the normal desktop, "Adreno 830 (NX789J)" in Device Manager and a GPU page in Task Manager.
4. Direct3D 9, 10 and 11 games need nothing. For a Direct3D 8 or 12 game, drag its .exe onto the desktop shortcut "Direct3D for a
   game". Drag it there again to undo. Anti-cheat software may object to the extra files. If a Direct3D 9 game makes trouble, the
   shortcut works for it too and gives it its own copy of DXVK.

   Counter-Strike: Global Offensive (legacy) needs this in its Steam launch options:
   ```
   -allow_third_party_software -force_vendor_id 0x1002 -force_device_id 0x73df
   ```
   These are the game's own switches. By default it only loads files signed by companies it knows, and this driver is test-signed; the
   first switch allows it. If the game still refuses the driver, use `-insecure` instead. Servers protected by VAC will most likely
   refuse you either way, because Windows runs in test mode. The game also only accepts graphics chips from makers it knows; the
   other two switches name one. Other Source engine games may need them as well.

   Counter-Strike 2 needs nothing with Direct3D 11. For Vulkan add `-vulkan -allow_third_party_software`.
5. For big games set the Windows page file to 4-8 GB (System > About > Advanced system settings > Performance). With the small default
   one, games at high settings ran out of memory.

If the picture does not come, wait. After two failed starts the driver turns itself off and Windows uses its basic one. To remove
everything: `graphics_install.ps1 -Remove`.

## 10. Speakers and microphone

Needs `nxbatt` 0.5.1 or newer (step 4), because the sound goes through its link to the ADSP.

1. Copy `/vendor/firmware/aw882xx_acf.bin` from **your own** phone to `C:\peach-stage1\audiofw\`. It has the amplifiers' settings.
2. Install, then restart:
   ```powershell
   C:\nx\tools\win\phone\audio_install.ps1
   ```
3. Start with the Windows volume low. The driver has its own upper limit (`Loud`, in 1/8 dB below full; 48 = -6 dB is the default and
   the most it accepts, a higher number is quieter). It also limits bass, peaks and heat, but that is not the maker's speaker
   protection, and hours at full volume have not been tested. If you hear rattling, turn it down.

The sound is corrected separately for the earpiece (left) and the bottom speaker (right). To compare with the plain sound, set the
DWORD `Tone` to 0 under `HKLM\SYSTEM\CurrentControlSet\Services\nxaudio\Parameters`; it counts from the next sound after 8 s of silence.

The microphone comes with the same driver: "Microphone (NX789J Audio)". If a program hears nothing, check Settings > Privacy & security >
Microphone. Its limits and settings: [KNOWN-ISSUES](KNOWN-ISSUES.md).

## 11. Motion sensor (auto-rotate)

Needs `nxbatt` 0.6.14 or newer (step 4), because the ADSP asks it for the sensor settings.

1. Those settings and the calibration come from **your own** phone and must not be shared. From a PC, with root on the phone's Android:
   ```powershell
   adb shell "su -c 'tar -cf /sdcard/sensors.tar -C / vendor/etc/sensors mnt/vendor/persist/sensors'"
   adb pull /sdcard/sensors.tar
   ```
   These two commands have not been run in this form yet: the development phone got its files from a backup of the stock firmware and of `persist`.
   `sensors_install.ps1` checks the file and says what is missing. Some custom ROMs may leave `config/json.lst` out; then take
   `vendor/etc/sensors` from the stock firmware.
2. Copy it to `C:\peach-stage1\sensors.tar` in Windows, then:
   ```powershell
   C:\nx\tools\win\phone\sensors_install.ps1
   ```
3. Restart and turn the phone. If the picture stays, check Settings > System > Display > Rotation lock. Undo with `sensors_install.ps1 -Remove`.

The ADSP writes its own calibration into `C:\Windows\System32\nxsns`. Keep that folder when you update.

## 12. Power

```powershell
C:\nx\tools\win\phone\power_install.ps1
```
Updates the buttons, battery and CPU drivers of an older installation and switches hibernation off, because Windows would otherwise switch the phone
off in standby (see [KNOWN-ISSUES](KNOWN-ISSUES.md)). On a new manual installation run only `powercfg /h off`. If Windows signs in by itself
with the account `nx`, also run `Set-LocalUser -Name nx -PasswordNeverExpires $true`, or the automatic sign-in stops after 42 days.

## 13. Windows updates

The monthly updates work: 26300.9457 → 26300.10251 (December 2026) was installed on the development phone. **Check each one before the restart.** The UEFI
patches Windows' boot loader and kernel while they start, and a new build could move the places it looks for. Then Windows would not start any more.

1. Once, so that Windows Update does not replace the drivers of this project:
   ```powershell
   C:\nx\tools\win\phone\winupdate_check.ps1 -BlockDrivers
   ```
2. Install the update in Settings. **Do not restart yet.** Switch off automatic restarts, or install when you have the time to finish.
3. As administrator:
   ```powershell
   C:\nx\tools\win\phone\winupdate_check.ps1
   ```
   It compares the waiting files with the running ones. Restart only if it says **OK**. If it says **DO NOT RESTART**, open an issue with its output. Undoing an
   update that waits for a restart was not tried here.
4. Restart. The phone may restart twice by itself. Put it on power first.

The check covers only what the UEFI patches. It cannot promise that every driver works with the new build.

The first start of each game after an update is slower, because Windows translates x86/x64 programs again: Counter-Strike 2 ran at 69-79 fps in the first start and
87-96 fps in the second.

## Checking it worked

- Device Manager: no yellow marks on the NX devices (`nxtouch`, `nxkeys`, `nxbatt`, `nxucm`, `nxpeach`, `nxwifi`,
  `nxbt`, `nxhfp`, `nxsens`).
- Taskbar: battery percentage, and Wi-Fi with networks listed.
- Each driver writes its state under `HKLM\SYSTEM\CurrentControlSet\Services\<driver>\Parameters`: phase
  strings, counters and error codes. That is the first place to look when something is off. The meanings are in the
  per-driver `TEST.md` / `RESULTS.md` files.
- `C:\peach-stage1\autoarm.log` shows the boot task's decisions.
