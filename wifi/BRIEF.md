# Task: Windows 11 ARM64 Wi-Fi for the RedMagic 10 Pro (NX789J, Snapdragon 8 Elite / SM8750)

Windows 11 ARM64 (build 26300) runs bare-metal on this phone through a custom UEFI (EDK2 / Mu-Silicium, derived from
the "Project-WyUEFI" NP05J port). Goal: get the built-in Wi-Fi working in Windows.

## Rules (hard)
- Work ONLY inside `C:\zte\woa-redmagic\wifi\`. Read other files under `C:\zte\woa-redmagic\` if useful; do not
  modify them.
- Do NOT connect to, flash, reboot, or write anything on the phone (no adb, fastboot, EDL, SSH). Another agent is using
  the phone. Never write to any boot/firmware partition. Deliver code and instructions; testing on the phone is done
  later by the owner's other agent.
- No account sign-ups, purchases, or publishing anything online.

## Known facts
- Wi-Fi chip: Qualcomm "peach" (WCN788x / FastConnect 7900 family), expected PCI ID 17CB:110E (listed in the stock
  Android cnss2.ko aliases; not yet read from the device). Device tree node `qcom,cnss-peach` in
  `C:\zte\woa-redmagic\dt\live.dts` (regulators, wlan-en / sw-ctrl GPIOs, PCIe0).
- No public Windows driver for DEV_110E was found (Microsoft Update Catalog empty; Snapdragon X2 laptops use
  FastConnect 7800 / QCC2072). Verify this yourself; if a usable Windows ARM64 driver exists, that is the best path.
- Firmware side: PCIe0 is currently disabled in our ACPI (DSDT has PCI0/RP00/WCN0 behind switches, MCFG removed when
  disabled). The PCIe link and WLAN power must be brought up before Windows. UEFI sources/overlay:
  `C:\zte\woa-redmagic\tools\nx789j_overlay.py`, notes in `C:\zte\woa-redmagic\PLAN.md`.
- Linux reference: qcacld / cnss2 / ath12k (peach support). Android kernel tree is in WSL under `~/kernel`.
- Building ARM64 Windows kernel drivers works here: NuGet WDK/SDK in `C:\zte\woa-redmagic\sdk\pkg`, build script
  `C:\zte\woa-redmagic\drivers\build.sh` (WSL clang-19 + lld-link; needs `drivers\loadcfg.c`). The phone has test
  signing enabled.

## Deliverables (in `C:\zte\woa-redmagic\wifi\`)
1. `FINDINGS.md`: is there an existing Windows driver; if not, the realistic plan (firmware bring-up steps for PCIe0 and
   WLAN power, driver approach, estimated effort, risks).
2. Any code you write (driver skeleton, UEFI/ACPI changes as patches or new files), buildable where possible.
3. When finished, create the file `C:\zte\woa-redmagic\wifi\done` containing a short summary of what you did and what
   to test. Create it LAST, only when everything else is written. If you get blocked, still create it and say why.
