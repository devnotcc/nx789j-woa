# Round W5-1: make 5 GHz Wi-Fi receive on the NX789J (Windows 11 ARM64, Qualcomm "Peach v2" / WCN7850-class)

Big research + code round for Gemini. Same working style as the touch rounds (ui\touch\): small testable steps, one
`done-N` file per finished step (write it the moment you finish or stop for any reason), a TEST.md section per step,
results come back in `ui\wifi5g\RESULTS.md` (written by the owner's other agent). Do not wait for permission between steps.

## Hard rules
- Write ONLY inside `C:\zte\woa-redmagic\ui\wifi5g\`. Read anything under `C:\zte\woa-redmagic\`. To change the
  driver, copy `C:\zte\woa-redmagic\ui\wifi\nxpeach\*` (the CURRENT production source, mode 11, used with WiFiCx nxwifi) to
  `ui\wifi5g\nxpeach\` and work there; keep its build script working (WSL clang, see `C:\zte\woa-redmagic\ui\wifi\nxpeach\build.sh`).
- Do NOT connect to the phone (no SSH/adb/EDL/network). The owner's agent builds, signs, installs and tests.
- Never touch firmware partitions/boot images/UEFI. Firmware files are proprietary: don't publish them.
- Never write the Wi-Fi SSID / passphrase / PMK / BSSIDs / MACs into any file.
- Every new behaviour must be behind a registry switch in nxpeach `Parameters`, DEFAULT OFF, so today's working
  2.4 GHz connection is unchanged unless the switch is set. Never send opaque/unknown WMI commands or values you
  cannot cite; cite file + function (+ offset for disassembly) for every command/value you add.
- No PMIC/RPMh/TLMM writes from the driver. No QFPROM/OTP writes. No firmware/BDF modification.

## Current state (verified)
- Wi-Fi works in Windows with the native UI on **2.4 GHz only** (WiFiCx nxwifi + nxpeach mode 11: MHI/QMI/WMI/HTT in
  kernel, WPA2 connect, data path). Huge history: `C:\zte\woa-redmagic\PLAN.md` (search "5 GHz"), `C:\zte\woa-redmagic\wifi\drv\PLAN.md` (Rounds 13-19,
  "5 GHz follow-up"), `C:\zte\woa-redmagic\wifi\drv\BRIEF16-19.md`, `C:\zte\woa-redmagic\wifi\drv\ANDROID-DIFF.md`.
- **5 GHz is RX-deaf**: scans visit all 28 5 GHz channels, probes are transmitted, but rx frame time ~0, zero WMI
  MGMT_RX on 5 GHz, survey/CCA show no receive progress. SINGLE vs DBS hw mode, ScanBand=5, both board files
  (bdwlan.elf / .eff), country US (5 GHz rules accepted), chain-mask commands: all no change.
- Rails: all WLAN rails incl. antenna-share L6K are voted pre-boot by UEFI (rail theory ruled out).
- **Best lead (firmware log, `C:\zte\woa-redmagic\wifi\fw\peach\Data20.msc` decode, old capture `m17/g6.dec`):**
  `phyrf_reset_IsChannelSwitchFCS: Scan FCS failed, phyId=1, doScanCalFcsFlag=1, reloadIni=0`
  (phyId=0 had reloadIni=1), plus `WMAC1_DIS:1` and coex `UwbSystemUpdateResult(10)`.
  Hypothesis: the 5 GHz PHY (phy 1 / WMAC1) never gets its INI/cal/config loaded or is disabled because the host never
  sends something Android sends (per-pdev / per-MAC init, SBS/DBS dual-MAC config, a PDEV param, or an INI-derived WMI).

## NEW evidence I pulled from the phone's stock Android (read-only), in `ref\`
- `ref\peach\etc_WCNSS_qcom_cfg.ini`, `ref\peach_v2\etc_WCNSS_qcom_cfg.ini`: the stock qcacld INI (we are peach_v2).
  Notable: `gDualMacFeatureDisable=0`, `enable_sbs=1`, `gSetTxChainmask1x1=1`, `gSetRxChainmask1x1=1`,
  `gChannelBondingMode5GHz=1`.
- `ref\qca_cld3_peach_v2.ko` (19.8 MB, HAS symtab) = the stock Android WLAN host driver for our chip, plus
  `ref\qca_cld3_peach.ko`, `ref\cnss2.ko`. This is the ground truth for what Android sends.

## Steps
1. (done-1) Map how the stock driver turns the INI into WMI at start-up: INI keys -> cfg -> WMI commands sent between
   WMI READY and the first scan (WMI_INIT resource config fields, WMI_PDEV_SET_HW_MODE (which mode id with
   enable_sbs=1 / dual-mac enabled), WMI_PDEV_SET_MAC_CONFIG / dual-mac config, per-pdev PDEV_SET_PARAMs, chain masks,
   WMI_PDEV_SET_REGDOMAIN, any "ini"/"phy"/"FCS"/"cal" related commands, coex/UWB config). Use symbols in
   qca_cld3_peach_v2.ko (aarch64 objdump/readelf in WSL; strings; Ghidra if available) together with the public qcacld-3.0
   sources (CodeLinaro / Android kernel mirrors) for the matching command IDs and TLV layouts. Then diff against what
   `C:\zte\woa-redmagic\ui\wifi\nxpeach` actually sends (list both sequences side by side in `ui\wifi5g\SEQUENCE.md`).
2. (done-2) Look specifically for what makes firmware set `reloadIni=1` / enable WMAC1 for phy 1: search the
   firmware log string tables (`C:\zte\woa-redmagic\wifi\fw\peach\Data20.msc` decoder is in the project, see PLAN.md) and the host
   module for commands that carry per-phy/per-mac INI or cal (e.g. WMI_PDEV_SET_HW_MODE with SBS, dual-mac / MAC
   config, `WMI_PDEV_*_INI*`, `WMI_*CAL*`, coex "UWB" config). Rank candidates.
3. (done-3+) Implement the top 1-3 candidates in `ui\wifi5g\nxpeach\` behind default-off switches (e.g. `W5Sbs=1`,
   `W5DualMacCfg=1`, `W5InitPhy1=1`), with per-switch counters/ack status in the registry and a 5 GHz-only scan
   counter (`W5Scan5gFrames`, per-channel rx counts) so one remote run decides it. TEST.md: exact install / switch /
   read-back / rollback for each.
Write findings with citations in each done-N. Partial results are welcome: write done-1 as soon as step 1 is solid.
