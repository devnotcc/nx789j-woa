# Round W5-4: 5 GHz RX-deaf — look at the board RF front end (antenna switch / FEM / LNA control), not the host WMI

Research round for Gemini (Antigravity). Same working style as W5-1..W5-3 (`BRIEF.md`, `done-1..7`, `RESULTS.md`): small
steps, write `done-8`, `done-9`, ... the moment a step is finished or you stop for any reason. Do not wait for permission
between steps. Results of tests come back in `RESULTS.md` (written by the owner's other agent, Claude).

## Hard rules
- Write ONLY inside `C:\zte\woa-redmagic\ui\wifi5g\`. Read anything under `C:\zte\woa-redmagic\`.
- Do NOT connect to the phone (no SSH/adb/EDL/network to it, no `ssh nx*`, no scripts that reach it). Claude runs
  everything on the phone and reports back.
- Never touch firmware partitions, boot images, UEFI, the ESP. Firmware/BDF files are proprietary: never modify them.
- Never write the Wi-Fi SSID / passphrase / PMK / BSSIDs / MACs into any file.
- NO GIC access of any kind. NO TLMM register *sweeps* (reading the TLMM interrupt registers of many pins from a Windows
  driver crashed the phone into memory-dump mode; Gunyah owns parts of TLMM). If you want TLMM/PMIC state read on the
  phone, write an explicit, SHORT list (pin number -> register offset -> why) into a `READS-W5-4.md`; Claude reviews
  and runs it. Writes to TLMM/PMIC/RPMh are out of scope for this round (propose them in writing only, with citations).
- Every value you claim must be cited: file + line (DTS, source) or file + function + offset (disassembly).

## What is already ruled out (don't repeat; details in RESULTS.md, W5-2/W5-3-ANALYSIS.md, SEQUENCE.md, RANKING.md)
Host-side WMI/QMI differences: SBS/feature set, dual-MAC config, HW mode, init flags/vdevs/host service flags, band-to-MAC,
BDF choice (.elf/.eff, nubia BDF), soft SKU, chain masks, regulatory/channel list (fw visits all 5 GHz channels, US),
xLNA management (identical to Android on both pdevs), BT_EN (raised, no change), WMAC1_DIS / MCI GPM / "Scan FCS failed"
(also present on Android -> normal). Firmware log on Windows: phy 1 tunes and transmits probes, but `preRxFrameUsec` stays 0
=> the 5 GHz receive path is dead at RF level.

## The new angle
On many Qualcomm phones the 5 GHz (and 6 GHz) RF front end — antenna switch, FEM, external LNA, diplexer — is controlled
partly by AP-side GPIOs / PMIC GPIOs / regulators that the Android kernel sets via pinctrl/regulator consumers of the
cnss/WLAN node, by the modem/RFFE (antenna sharing with cellular, "ant switch" / "wlan_ant_switch" / "rffe"), or by
"sw_ctrl" lines. Under Windows only what the UEFI boot app (`tools/usbhost`, PCIe0 + WLAN rails) and nxpeach set is set.
If one of those lines is in the wrong state, 2.4 GHz can work while 5 GHz receives nothing.

## Steps
1. (done-8) Inventory. From the device trees (`C:\zte\woa-redmagic\dt\live.dts` = live Android DT, plus `dt\vb_*.dts`,
   `dt\dtbo_*.dts`), list EVERYTHING attached to the WLAN/BT combo and its RF: the cnss-peach / `qcom,cnss-*` node(s)
   (all `*-gpio`, `pinctrl-*` states and what each pin group configures: function, drive, bias, output level),
   `vdd-*`/`*-supply` regulators with voltages, `qcom,wlan-ant-switch*`, `sw_ctrl`, `xlna`, `fem`, `rffe`, antenna-sharing
   with the modem (`qcom,*ant*`), PMIC GPIO children referenced, and any nubia/ZTE-specific WLAN nodes. Table:
   name -> pin/regulator -> Android state -> who sets it under Windows today (UEFI boot app / nxpeach / nobody), with
   citations into `tools/usbhost/*.h|*.c` and `ui/wifi/nxpeach/*` for the "Windows" column.
2. (done-9) Cross-check with the stock Android host driver/kernel modules in `ui\wifi5g\ref\` (`cnss2.ko`,
   `qca_cld3_peach_v2.ko`) and any other `.ko` you find under `C:\zte\woa-redmagic\` (search for cnss_utils,
   wlan_firmware_service, icnss, rfkill/antenna modules): which of those pins/regulators does Android actually toggle
   during WLAN power-up or band switch (function names + offsets)? Note anything that depends on the band
   (2.4 vs 5 GHz) or on "antenna sharing"/"ant switch" with the modem.
3. (done-10) Ranking + test plan: the top candidates for "5 GHz RX dead", each with (a) an exact read-only check Claude can
   run under Windows (explicit short register list in `READS-W5-4.md`; PMIC reads go through the existing read-only SPMI
   observer path used by `ui\keys\nxkeys`), (b) the expected Android value, (c) the write that would fix it, written as
   a proposal only (register, value, citation), for the owner to approve.
Partial results are welcome — write done-8 as soon as the inventory table is solid.
