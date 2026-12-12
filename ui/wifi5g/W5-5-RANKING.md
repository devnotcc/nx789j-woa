# W5-5 Step 3: Ranked Hypotheses for "5 GHz RX Dead"

## Explicitly Excluded (Already Tested or Ruled Out)
- **Host WMI/QMI (W5-1..W5-3)**: `W5Sbs`, `W5DualMacCfg`, `W5InitHostSvc`, `W5InitVdevs`, `W5InitBandToMac`, `W5ChainMask5g`, hw_mode 5, `QmiColdBootCal=4`, `QmiHostCapAux=1`, `WmiCoexBtcMode=0/1/2` (`RESULTS.md:22-50, 70-75`, `wifi\drv\TEST.md:534-541`).
- **xLNA (`ScanXlnaStats`)**: `wal_pm_set_xlna` and `wlan_arbiter_xlna_bypass` run identically on `pdev 1` on Windows and Android (`RESULTS.md:105-110`).
- **W5-4 Tested Items**: `TlmmWcnMux=3` (GPIO 18/19 -> func 1, `RESULTS.md:116-117`), `L6K` ant-share rail (voted 1800 mV mode 7 in `tools\usbhost`, `RESULTS.md:118`), `QmiAntennaSwitch=1` (`0x5e NOT_SUPPORTED`, `RESULTS.md:120`), `BtEnPhase 9` (PM8550VE SID5 GPIO3 raised high, `RESULTS.md:85-90`).
- **Board ID `0xff` / BDF / `regdb.bin` (W5-5 Step 1)**: Both Android (`cnss2.ko` `0x24f44..0x24f4c`, `0x25774..0x25784`) and Windows (`peach_wlfw.c:826, 1225-1239`) get `board_id = 0xff` and load `bdwlan.eff` with `file_id = 0xff`. `QmiBoardIdOverride=6` and `bdwlan.e06` were also tested and failed (`wifi\drv\TEST.md:535, 539`).

---

## Ranked Hypotheses

### Rank 1: 5 GHz External FEM (`QXM1096` / `QXM1086`) Unpowered or Failing MIPI-RFFE Probe (`phyFem.c`)
- **Why #1**: WCN7880 uses MIPI-RFFE to probe and initialize external 5 GHz FEMs (`Data20.msc` IDs `20587`, `20588`, `20592`, `20593`, `20645..20647`, `18599..18602`). An unpowered or unresponding 5 GHz FEM leaves 2.4 GHz working normally while 5 GHz is completely RX-deaf (`preRxFrameUsec = 0`, `W5Scan5gFrames = 0`).
- **Gap**: None of `phyFem.c` diag IDs (`20587..20593`, `18599..18602`) have been read on Windows (mode 8 diag only captured the first 400 slots).
- **Discriminator**: Capture `phyFem.c` (`20587, 20588, 20592, 20593`) and `XFEM_STATE_5G_CH0..3` (`18599..18602`) on Windows (and compare with Android `cnss_fw_logs`). If `prod_5g_ch01 == 0` or `g_rffe5g01 == 0`, the 5 GHz FEM is not responding on MIPI-RFFE (e.g., missing FEM supply rail or FEM enable GPIO).

### Rank 2: 5 GHz RF / Antenna Switch Path Stuck Due to Missing Modem (`MPSS`) / WCI2 / `AntShare` State
- **Why #2**: Android boots MPSS and connects `cnss2.ko` to MPSS COEX QMI service `0x22` (`0x2dcfc`, `0x2fce4`). Windows does not boot MPSS, and Windows mode 8 diag shows WCI2/MWS activity (`21460 COEX_MWS_WCI2_INIT` in `diag16e.dec:12`; `21324 COEX_MWS_QMI_DUMP` in `diag16c.dec:268`). `Data20.msc` also shows firmware antenna-sharing / GPIO-switch logic (`21202 AntShare BDF Flags`, `21376/21379 Modem is considered offline`, `21640 ant switch: gpio(%u) set(%u) chain(%u)`, `21656..21667 AntShState` / `PA_UNMUTE`).
- **Caveat**: `QmiAntennaSwitch=1` returned `0x5e NOT_SUPPORTED` (`RESULTS.md:120`), and `RESMGR_CHMMGR_DB_UPDATE` shows 5 GHz chainmask `0x3` (`diag16e.dec:17`). So if this is active, it would be via WCI2/GPIO/BDF `AntShare` rather than QMI `WLFW_ANTENNA_SWITCH`.
- **Discriminator**: Check diag IDs `21202`, `21376`, `21379`, `21640..21642`, `21656..21667` on Windows (and compare `21460` / `21202` with Android `cnss_fw_logs`).

### Rank 3: 5 GHz Calibration / Aux 5G Synth Failure (`phy_dev_PkDetCal.c`, `rfaConfig.c`)
- **Why #3**: Even with `QmiColdBootCal=4` (`diag_m8cal.dec:316-323, 444-448`), firmware logs `calStatus check failed` (`19845`), `DCOC search failed and apply golden value` (`19841`), and `pkdet_enable :: cal data failed sanity so disabled instead` (`19853`). `Data20.msc` also has `20779 Aux 5G synth config: Synth status check Failed!!!`.
- **Caveat**: We do not yet know whether `19841/19845/19853` also happen on Android (`RESULTS.md:92`), and DCOC golden fallback / pkdet disable normally degrades TX/RX linearity rather than causing 0 frames at close range.
- **Discriminator**: Check if `19841/19845/19853` and `20779` appear in Android `cnss_fw_logs`, and check `20779` on Windows.
