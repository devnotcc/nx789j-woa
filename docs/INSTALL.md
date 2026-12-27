# Install guide: Windows 11 ARM64 on the RedMagic 10 Pro / 10S Pro (NX789J)

> **Read [DISCLAIMER.md](../DISCLAIMER.md) first.** This guide wipes your Android data and writes partitions over EDL.
> It is written for people who already know fastboot, EDL/Firehose, WSL and DISM. If a step does not match what you
> see, **stop**. Do not improvise on a phone whose anti-rollback fuse is one-way.

What you end up with:
- A 3-second picker at power-on: Vol-Up = Android, Vol-Down = UEFI → Windows, Power = confirm. With no key, Android
  boots.
- Android unchanged on its own slot, with ~117 GiB userdata.
- Windows 11 ARM64 on a new 100 GiB `win` partition plus a 512 MiB `esp`, both carved from the end of userdata on LUN0.

Nothing here writes XBL, ABL, TZ, HYP, modem, vbmeta or any firmware partition. The only partitions written are
`boot_a` (LUN4) and, on LUN0, the GPT plus `metadata`, `userdata`, `esp` and `win`.

---

## 0. Requirements

**Phone**
- RedMagic 10 Pro or 10S Pro (same hardware, NX789J) with an **unlocked bootloader**, a custom or rooted Android (KernelSU or Magisk), USB debugging.
- Tested: 12 GB / 256 GB, Android on slot `_a`. On a 512 GB or 1 TB unit every sector number in `install/edl/` is
  wrong. Regenerate them (step 4).

**EDL**
- A Firehose programmer that works for the NX789J, plus Qualcomm's `QSaharaServer`, `fh_loader` and
  `qcedlcmdhelper` (or an equivalent such as `edl` by bkerler). These are **not** included.
- Enter EDL: power off, hold **Vol-Up + Vol-Down**, plug in USB. A Qualcomm 9008 COM port appears.

**PC**
- Windows 10/11 x64 with admin rights, ~150 GB free.
- WSL2 with Ubuntu 24.04: `clang-19 lld-19 llvm-19 python3 python3-pip git make device-tree-compiler acpica-tools`,
  plus whatever Project-WyUEFI's build needs (see its README).
- Python 3 on Windows: `pip install uefi_firmware`.
- A **Windows 11 ARM64 ISO**, your own media and licence. Tested: build 26300 `en-us`. You need
  `sources\install.wim` from it.
- **A USB 2.0 hub with its own power supply, and NOT a USB-PD hub** (e.g. a plain hub with a 5 V micro-USB or barrel
  power input), plus a USB keyboard and mouse. Until the drivers are installed this is the only way to control Windows:
  - The UEFI cannot switch on the phone's 5 V output (the PMIC function for it is a stub), so the hub has to power
    itself.
  - A USB-PD hub or dock is a power *source*. It takes the host data role, and without a PD role swap the phone ends up
    as the USB device instead of the host.
  - A USB-C to USB-A OTG adapter in front of the hub is fine.
- Optional: the WDK, for `asl.exe` (loads the ACPI table, step 7) and for building the drivers yourself.

**Paths.** Most scripts assume this repo lives at `C:\zte\woa-redmagic` (`/mnt/c/zte/woa-redmagic` in WSL), and
Project-WyUEFI at `~/woa/Project-WyUEFI` in WSL. Clone to those paths or edit the `WR=` / `ROOT=` lines.

```powershell
git clone https://github.com/devnotcc/nx789j-woa C:\zte\woa-redmagic
```

---

## 1. Back up everything (do not skip)

Over EDL, read and store, **off the phone**:

| What | Why |
|---|---|
| LUN0 GPT primary + backup (`read_gpt0_now.xml`: first 6 and last 5 sectors) | You need these to carve and to undo the carve |
| LUN4 GPT primary + backup, `boot_a`, `recovery_a` | Restore the original boot chain if anything goes wrong |
| `uefi_a`, `modem_a`, `bluetooth_a`, `abl_a` (read only!) | Source of the stock DXEs and firmware for the build |
| Ideally every LUN | A full read lets you put the phone back exactly |

Also back up your Android data. **Step 5 wipes userdata.**

Write down the sha256 of your original `boot_a`. You will check against it before every boot-partition write.

---

## 2. Extract what the build needs from your own phone

None of this can be redistributed, so it comes from your dumps:

1. **Stock UEFI DXEs** from `uefi_a`:
   `python tools/fvx.py uefi_a.img stockfw/uefi_a_dxe`.
   Panel XMLs and other raw files go to `stockfw/rawfiles/`; `tools/fvcfg.py` finds the memory-map config.
2. **Live device tree.** From Android: `adb shell su -c 'cat /sys/firmware/fdt' > dt/live.dtb`.
   The overlay strips the `/chosen` snapshot properties.
3. **Wi-Fi firmware.** Mount `modem_a.img` (FAT) read-only and copy its whole `peach` firmware folder into one local
   folder. The driver needs `amss20.bin`, `regdb.bin`, `bdwlan.elf` / `bdwlan.e*`, `aux_ucode20.elf`,
   `phy_ucode20.elf`, `tmel_peach_20.elf` and `qdss_trace_config_v2.cfg`. On Windows they end up in
   `C:\peach-stage1\fw\`. The scripts check the hash of `amss20.bin` against the tested firmware.
   `provision_offline.ps1` patches that check to your file's hash and warns you when it differs.
4. **Bluetooth firmware** from `bluetooth_a`: `brhbtfw20.tlv` plus `brhbtnv20.*`, in another local folder. On Windows
   they end up in `C:\peach-stage1\bt\`.

The ADSP (battery and charging) firmware is **not** copied. The boot app loads it straight from `modem_a` at every
boot.

---

## 3. Build the UEFI and the Combined BOOT image (WSL)

1. Clone [Project-WyUEFI](https://github.com/tanaiporserver/Project-WyUEFI) (tested at commit `9a89af2`) into
   `~/woa/Project-WyUEFI` and run its NP05J hybrid staging (`build_np05j_hybrid.sh` up to step 3/7). Our build starts
   from that workspace. Also build its boot-image repacker for the host
   (`android/native/piano-boot-repack.c` → `~/woa/routeb/boot-repack-host`).
2. Put your original boot image at `edl/orig_boot_a.img` (the build wraps it, so Android keeps booting from it).
3. Build:
   ```bash
   bash /mnt/c/zte/woa-redmagic/tools/build_routeb.sh RELEASE
   ```
   This runs `tools/nx789j_overlay.py`, which swaps NP05J's DXEs for your stock ones and patches them (every patch
   asserts the original bytes first). It also sets the panel, memory map and DTB, and adds the ACPI `_LPI` idle
   states (`tools/patches/lpi_asl.py`) and the Windows tile that runs `\EFI\nx\UsbHost.efi` first. It then builds the
   portrait selector (`routeb/selector`) and repacks your boot image as **`routeb/out/boot_a-combined.img`**.
4. The script checks that unpacking the combined image gives back your original `boot_a` byte-for-byte. If that check
   fails, do not flash.

If an overlay patch reports a byte mismatch, your stock firmware differs from the tested one. Stop and compare
before forcing anything.

---

## 4. Build the Windows disk images (PC + WSL)

1. Mount the ISO. Find the edition index:
   `dism /Get-WimInfo /WimFile:X:\sources\install.wim`
2. Unzip the release (`nx789j-woa-drivers-*.zip`), e.g. to `C:\nx\pkg`. Then, in an **elevated** PowerShell:
   ```powershell
   C:\zte\woa-redmagic\tools\win\build_win_vhdx.ps1 -Wim X:\sources\install.wim -Index 1 -Package C:\nx\pkg -WifiFw C:\nx\wifi-fw -BtFw C:\nx\bt-fw
   ```
   `-Package` **preinstalls the drivers and the whole setup** (`tools/win/provision_offline.ps1`), so you do not have
   to do POST-INSTALL by hand. Leave out `-WifiFw` / `-BtFw` if you do not have that firmware; those parts are then
   skipped. Without `-Package` you get a bare Windows and do POST-INSTALL by hand.

   This makes `C:\woa-win\nx789j-win.vhdx`: 4K-sector disk with a 512 MiB FAT32 ESP and an NTFS partition sized to
   the `win` partition. The BCD has test-signing, no integrity checks, hypervisor launch off, `sos`/`bootlog`, and no
   recovery. `tools/win/unattend.xml` creates local admin `nx` with a blank password and autologon, and skips OOBE.
   Change the unattend file if you want something else.
   On some PCs `bcdboot` copies the boot files but then fails to create the store ("BFSVC Error: Failed to create a new
   system store. Status = [c0000035]"). The script then builds the BCD with `bcdedit` and carries on.
3. WSL: split it into partition images and make sparse images that Firehose accepts:
   ```bash
   bash /mnt/c/zte/woa-redmagic/tools/win/parts_from_vhdx.sh
   python3 /mnt/c/zte/woa-redmagic/tools/win/coarse_simg.py ~/woa/winparts/win.img ~/woa/winparts/win-coarse.simg
   python3 /mnt/c/zte/woa-redmagic/tools/win/coarse_simg.py ~/woa/winparts/esp.img ~/woa/winparts/esp.simg
   ```
   Use `coarse_simg.py`, not `img2simg`. `fh_loader` cannot take 4K-exact chunk lists or FILL chunks.
4. With `-Package` the ESP already has what it needs. Without it, put these on the ESP before converting, or add them
   later with UEFI fastboot (`tools/esp_add.ps1`):
   - `\EFI\nx\UsbHost.efi` (from the release zip, `boot/UsbHost.efi`)
   - `\EFI\nx\adsp`: an empty file. It is a persistent flag: start the ADSP (charging + battery) at every boot.

## 5. Carve LUN0 and write Windows (EDL, **wipes Android data**)

1. Generate the new GPT from **your** LUN0 GPT dump:
   ```powershell
   python tools\carve_lun0.py lun0_gpt_main.bin lun0_gpt_backup.bin install\edl --win-gib 100 --esp-mib 512
   ```
   It shrinks `userdata` and appends `esp` and `win` entries. Primary and backup are rewritten with checked CRCs.
   Compare the printed layout with `install/edl/layout.txt`. Fix the sector numbers in `carve_and_write_win.xml`
   (`metadata`/`userdata` erase starts, `esp`/`win` starts and lengths) to match your output.
2. Copy `esp.simg`, `win-coarse.simg`, `lun0_gpt_main_new.bin` and `lun0_gpt_backup_new.bin` into `install\edl`.
3. EDL session (replace `COMn` and the programmer path):
   ```powershell
   QSaharaServer -p \\.\COMn -s 13:<path>\programmer.elf
   qcedlcmdhelper -p COMn -m xml -f install\edl\configure_zte.xml
   fh_loader --port=\\.\COMn --memoryname=ufs --search_path=install\edl --sendxml=read_gpt0_now.xml --skip_config --noprompt
   ```
   The `pre_gpt_*0.bin` files it reads **must be byte-equal** to the dump you generated from. If they are not, stop.
   ```powershell
   fh_loader --port=\\.\COMn --memoryname=ufs --search_path=install\edl --sendxml=carve_and_write_win.xml --skip_config --noprompt
   fh_loader --port=\\.\COMn --memoryname=ufs --search_path=install\edl --sendxml=verify_gpt0.xml --skip_config --noprompt
   fh_loader --port=\\.\COMn --memoryname=ufs --search_path=install\edl --sendxml=power_reset.xml --skip_config --noprompt
   ```
   `verify_gpt0.xml` reads back `ver_gpt_*0.bin`. These must equal `lun0_gpt_*_new.bin`.
4. Android boots and formats userdata and metadata like after `fastboot -w`. If the first boot loops with vold or
   metadata errors, send `wipe_data_again.xml` and let it do one clean boot.

## 6. Flash the Combined BOOT image (from rooted Android)

```powershell
adb push routeb\out\boot_a-combined.img /data/local/tmp/boot_a-combined.img
adb shell "su -mm -c 'sha256sum /data/local/tmp/boot_a-combined.img'"
adb shell "su -mm -c 'dd if=/data/local/tmp/boot_a-combined.img of=/dev/block/by-name/boot_a bs=4M; sync'"
adb shell "su -mm -c 'sha256sum /dev/block/by-name/boot_a'"
```
The readback hash must equal the pushed file's hash. Then `adb reboot`. You should see the picker. Let it time out
(Android) once to confirm Android still boots.

If the phone lands in fastboot or loops, **do not keep power-cycling** (each failed boot uses up a slot retry). Go to
EDL and send `install/edl/restore_android_boot.xml` with **your** original `boot_a` and LUN4 GPT
(`good_gpt_main4.bin`/`good_gpt_backup4.bin`, read from your phone in step 1). nubia's fastboot is read-only, so EDL
is the repair path.

## 7. First Windows boot

At the picker press **Vol-Down**, then **Power** → UEFI menu → *Windows 11 ARM*. The tile starts `UsbHost.efi`
(USB host mode, PCIe0, ADSP, ACPI patches), then Windows Boot Manager.

The first boot runs setup with the unattend file and logs in as `nx`. You get the desktop on the framebuffer. USB
keyboard and mouse work through the **separately powered, non-PD USB 2.0 hub** from the requirements. Touch does
not work yet, and a PD hub or charger will not work for input at this point. Charging works from the first boot if
`\EFI\nx\adsp` is on the ESP (step 4), because the boot app starts the ADSP before Windows. Battery % and USB-C role
switching come with the drivers.

**With `-Package`:** at the end of setup, before the first login, `SetupComplete.cmd` runs
`C:\peach-stage1\setup\firstboot.ps1`. It:
- trusts the test certificate and writes the driver settings
- starts crash recovery, CPU scaling and the fan service
- installs keys and battery right away (battery % appears on the first boot)
- stages the touch, USB-C and Wi-Fi drivers, registers the Wi-Fi tasks and sets up the USB cable link
- loads the ACPI table that adds the touch and USB-C devices, arms Wi-Fi, and **restarts once after 60 s**

After that restart, touch, Wi-Fi (connect from the network flyout), Bluetooth and USB-C role switching work. The hub
is only a fallback from then on. The log is in `C:\peach-stage1\setup\firstboot.log`. The setup boot itself keeps
the stock ACPI tables, so the powered hub works there exactly as on a bare install.

**Without `-Package`:** follow **[POST-INSTALL.md](POST-INSTALL.md)** to install the drivers and helper tasks by hand.

> The `-Package` path was checked on the PC: an image was built with it and its contents verified, and every staged
> script parses. It has **not yet been run on a phone.** If something fails, `firstboot.log` shows which step, and
> POST-INSTALL has the manual steps.

**Graphics and speakers** are a separate step in both cases, because they need firmware files from your own phone:
[POST-INSTALL](POST-INSTALL.md) steps 9 and 10. Until then Windows uses its basic display driver. Keep the screen timeout at *Never*.

## Going back to Android only

See [RESTORE-ANDROID.md](RESTORE-ANDROID.md).
