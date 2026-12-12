# Back to Android only (uninstall)

There are two levels. **Level A is enough for normal daily Android and keeps all data.** Level B gives the Windows
space back but **wipes Android data**.

## Level A: no picker, no UEFI (no wipe)

Put your **original** `boot_a` back (the one you dumped in INSTALL step 1). From rooted Android:

```powershell
adb push orig_boot_a.img /data/local/tmp/orig_boot_a.img
adb shell "su -mm -c 'sha256sum /data/local/tmp/orig_boot_a.img'"
adb shell "su -mm -c 'dd if=/data/local/tmp/orig_boot_a.img of=/dev/block/by-name/boot_a bs=4M; sync'"
adb shell "su -mm -c 'sha256sum /dev/block/by-name/boot_a'"
adb shell "su -c 'rm /data/local/tmp/orig_boot_a.img'"
adb reboot
```

Both hashes must match the hash you wrote down in step 1. Use `su -mm`, because plain `su -c dd` to the block
device was denied once.

The phone now boots straight into Android. `esp` and `win` stay on disk, but Android ignores them.

If you flash a new ROM or boot image later, it simply replaces the combined image the same way.

**If it does not boot** (fastboot screen or boot loop), do not keep power-cycling. Enter EDL (power off, hold
Vol-Up + Vol-Down, plug in USB) and send `install/edl/restore_android_boot.xml`. It needs your `orig_boot_a.img` and
your LUN4 GPT dump (`good_gpt_main4.bin` / `good_gpt_backup4.bin`) in the search path. It rewrites boot_a, and both the
primary and backup LUN4 GPT, which also clears an "unbootable" slot flag. Then send `power_reset.xml`.

## Level B: remove `esp` + `win`, full-size userdata (**wipes Android data**)

Do Level A first. Back up your Android data. Then, in one EDL session with `--search_path` pointing at your carve
folder:

1. Read the current LUN0 GPT (`read_gpt0_now.xml`, renamed outputs). It must be byte-equal to the
   `lun0_gpt_*_new.bin` you flashed. If not, stop.
2. `undo_carve_lun0.xml`: writes your original LUN0 GPT (primary + backup) and erases `metadata` plus the first 64 MiB
   of `userdata`. Edit the sector numbers to match your layout.
3. `verify_gpt0.xml`: the readback must equal your original `orig_gpt_main0.bin` / `orig_gpt_backup0.bin`.
4. `power_reset.xml`. Android formats userdata at full size on first boot, like a factory reset. If the first boot
   loops with vold or metadata errors, send `wipe_data_again.xml` and let it do one clean boot.
