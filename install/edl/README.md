# EDL / Firehose XMLs

These are the exact XMLs used on the development phone (NX789J, 256 GB UFS, LUN0 = 61390848 × 4 KiB sectors).
**The sector numbers only fit that layout.** Regenerate the GPT with `tools/carve_lun0.py` from your own LUN0 GPT dump,
compare with `layout.txt`, and edit the `start_sector` / `num_partition_sectors` values before you send anything.

| File | Use |
|---|---|
| `configure_zte.xml` | Firehose configure (UFS, 4 KiB sectors). Send it with `qcedlcmdhelper` after Sahara. |
| `read_gpt0_now.xml` | Read LUN0 primary + backup GPT → `pre_gpt_main0.bin` / `pre_gpt_backup0.bin` |
| `carve_and_write_win.xml` | New LUN0 GPT + erase metadata/userdata head + write `esp.simg` and `win-coarse.simg` |
| `carve_lun0.xml` | The same carve without writing the Windows images |
| `verify_gpt0.xml` | Read back the LUN0 GPT after writing (`ver_gpt_*0.bin`) |
| `undo_carve_lun0.xml` | Original LUN0 GPT + erase metadata/userdata head (back to full-size userdata) |
| `wipe_data_again.xml` | Erase metadata + userdata head again (first-boot race after a carve) |
| `read_gpt4.xml` | Read LUN4 primary + backup GPT (the boot partitions live on LUN4) |
| `restore_android_boot.xml` | Original `boot_a` + known-good LUN4 GPT (primary and backup) |
| `restore_boot_and_gpt.xml`, `verify_boot_gpt.xml` | Older variant of the same restore, plus a readback check |
| `power_reset.xml` | Reboot out of EDL |
| `layout.txt` | The development phone's carve layout |

Every file named in these XMLs (`lun0_gpt_*`, `orig_boot_a.img`, `good_gpt_*4.bin`, `*.simg`) comes from **your** phone
or your own build. None of them is in this repo.

None of these XMLs touches XBL, ABL, TZ, HYP, modem or any other firmware partition. Keep it that way.
