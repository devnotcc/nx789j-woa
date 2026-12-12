# Open Questions for Hardware Testing (`ui\touch\`)

1. **Power rails (`pm_humu_l4` 1.8 V, `pm_humu_l14` 3.2 V)**:
   - Are both touch LDOs already left enabled by UEFI/display on boot?
   - Step 2 (`Mode = 2`) will answer this immediately: if `GoodixConfirmOk = 0` and `GoodixConfirmRx` is all `0x00` or `0xFF`, we will add an RPMh VRM vote for `pm_humu_l4` and `pm_humu_l14` (never touching PMIC registers directly).

2. **GT9916 Firmware Coordinate Mode vs THP Mode**:
   - Android uses `goodix_thp` (raw mutual/self frames). Mainline Linux `goodix_berlin_core.c` uses coordinate-report mode (`touch_data_addr` in `IC_INFO`).
   - Step 2 logs `GoodixTouchAddr` and `GoodixFwVer`; Step 3 checks whether touching produces `status & 0x80` coordinate events at `GoodixTouchAddr` or if a Berlin command to `GoodixCmdAddr` is needed to switch from THP/raw mode into coordinate mode.
