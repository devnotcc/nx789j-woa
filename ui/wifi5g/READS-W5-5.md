# READS-W5-5: Actionable Read-Only Checks for Phone (Claude)

All checks below are **read-only** (no GIC access, no TLMM sweeps, no writes).

## 1. Firmware Diag IDs (Windows `ScanXlnaStats`-style counter/last-args, plus Android `cnss_fw_logs` comparison)
Add or filter these `Data20.msc` message IDs (or check if already present in the pulled Android `cnss_fw_logs`!):
- **5 GHz MIPI-RFFE / FEM (`phyFem.c`, `phy_dev_fdmtCombCal.c`)** — **Highest priority (Rank 1)**:
  - `20587`: `phyProgFemCtrl prod_5g_ch01 / ext_prod_id_5g_ch01 / rev_id_5g_ch01`
  - `20588`: `phyProgFemCtrl prod_5g_ch23 / ext_prod_id_5g_ch23 / rev_id_5g_ch23`
  - `20592`: `phyProgFemCtrl g_initial_RFFE_fem 2g / 5g ch0/1 / 5g ch2/3`
  - `20593`: `xfemEnable / bandCode / RFFE2G_check_1093 / g_rffe5g01 / g_rffe5g23`
  - `18599..18602`: `XFEM_STATE_5G_CH0..3`
  - *What it tells us*: If `prod_5g_ch01 == 0` or `g_rffe5g01 == 0` on Windows (and nonzero on Android), the 5 GHz external FEM (`QXM1096`/`QXM1086`) is unpowered or unreachable on MIPI-RFFE.
- **WCI2 / MWS / AntShare (`wal_coex_init.c`, `wal_coex_mws.c`, `wal_soc_dev.c`, `wal_ant_share.c`)** — **Rank 2**:
  - `21202`: `COEX_MWS_INIT: AntShare BDF Flags = 0x%x`
  - `21376`, `21379`: `Modem is considered offline`
  - `21640..21642`: `ant switch: gpio(%u) set(%u) chain(%u)` / `ant switch error`
  - `21656..21667`: `COEX_MWS_ANT_DIVERSITY` (`AntShState`, `PA_UNMUTE`)
- **Aux 5G Synth / Cal (`rfaConfig.c`, `phy_dev_PkDetCal.c`)** — **Rank 3**:
  - `20779`: `Aux 5G synth config: Synth status check Failed!!!`
  - Check Android `cnss_fw_logs` for `19841` (`DCOC search failed`), `19845` (`calStatus check failed`), `19853` (`pkdet_enable :: cal data failed sanity`).

## 2. Targeted Single-Pin / Regulator Readbacks (Optional, if Rank 1 shows FEM unpowered)
- **L6K (`vdd-wlan-ant-share`)**: Already noted in `RESULTS.md:118-119` as cheap to verify via `nxkeys` SPMI read-only dump.
- **TLMM GPIO 202 / 203 (`wlan-host-sol-gpio` / `wlan-dev-sol-gpio`, `dt\live.dts:39835-39836`)**: Single-pin `TLMM_GPIO_CFGn` / `TLMM_GPIO_IN_OUTn` readbacks only (no sweep), low prior (`RESULTS.md:122`).
