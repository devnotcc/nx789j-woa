# Disclaimer

**Read this before you touch your phone.**

- This is an unofficial hobby research project. It is not affiliated with, endorsed by, or supported by nubia, ZTE,
  RedMagic, Qualcomm or Microsoft. All trademarks belong to their owners.
- Everything here is provided **"AS IS", with no warranty of any kind** (see [LICENSE](LICENSE)). You use it entirely at
  your own risk. The authors are not responsible for bricked devices, lost data, voided warranties, damaged batteries,
  dead SIMs, failed exams, or anything else that happens.
- It was developed and tested on **one** RedMagic 10S Pro (NX789J, 12 GB RAM / 256 GB UFS, global firmware). The 10 Pro and 10S Pro are the
  same hardware (both NX789J). Other
  variants (16/24 GB RAM, 512 GB / 1 TB storage, CN firmware), other firmware versions and other phones have **not**
  been tested. Partition offsets, memory maps and firmware hashes in this repo are for that one unit. You must
  regenerate them for yours (the guide explains how).
- The install **wipes your Android data** (userdata is shrunk to make room for Windows) and needs an **unlocked
  bootloader**, **root**, and Qualcomm **EDL** access with a programmer that works for your phone.
- **Never flash XBL, ABL, TZ, HYP, modem, or any other anti-rollback-protected image.** The anti-rollback fuse is
  one-way. A wrong image there is not recoverable, not even through EDL. Nothing in this repo flashes those
  partitions. Do not "improve" the guide by doing so.
- The Windows drivers talk directly to PMIC rails, PCIe PHYs, the SMMU and firmware mailboxes. A bug can hang or crash
  the phone, overheat it, or drain the battery. Do not leave the phone unattended while charging under Windows.
- The drivers are **test-signed**. Windows runs in test-signing mode, with integrity checks off, Secure Boot not in
  play, and a local admin account with a blank password (from the unattend file). Do not treat this as a secure
  daily-driver OS, and do not store anything important on it.
- Windows itself is licensed by Microsoft. You need your own Windows 11 ARM64 media and licence. This repo ships no
  Microsoft, Qualcomm or ZTE binaries. You extract firmware from **your own** phone.
- This is a hobby project (active as of 2026-12-30). There is no support channel and no promise of updates. Issues and PRs
  may go unanswered.

If any of this is a problem for you, stop here.
