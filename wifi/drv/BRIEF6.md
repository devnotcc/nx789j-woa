# Round 6: firmware reaches mission mode, then asserts (RDDM) ~20-40 ms later. Find out why.

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done6` (last step, also if blocked).

## Verified on the phone, 2026-12-01 (your nxpeach 0.5.0.0 mode 5; owner build 0.5.1.0 adds one capture)
Three mode-5 runs, all with SMMU share verified, Windows stable afterwards:
- BHI ok, READY at 11 ms, M0 at 12 ms, **BHIe of all 13 segments complete at 420 ms** (`BHIE TX status 0x80000001`),
  **EE=2 (AMSS) at 473 ms**.
- Run 1: IPCR 20/21 START completed (code 1); one RX packet arrived: a valid **QRTR v1 HELLO** from node 7
  (`01000000 02000000 07000000 feffffff 00000000 14000000 ffffffff feffffff | 02000000 e31e0000 0a000000 ...`).
- Then always: EE=3 (RDDM) about 20-40 ms after AMSS, MHISTATUS 0x0000FF05 (SYS_ERR). Run 3 crashed **before** the host
  started channel 20, so the assert does not depend on anything the host sends after AMSS.
- Run 2+3 had the **PMK8550 GPIO3 32.768 kHz sleep clock enabled** by the owner's boot app (registers 0x40..0x46 now
  `01 00 05 02 03 80`, were `00 00 04 00 01 80` = input/pull-down; the oneplus-open-windows WCN7850 fix). No change.
- BHI block after the crash (BAR0 0x100.., owner capture `MhiBhiAtEnd`, 300 ms after the end):
  ```
  100: 00000002 00000001 f3600000 00000000
  110: 00080000 09116c41 19bcd523 7f351ffb
  120: 00000000 ed08c6e2 00000003 99bcd523
  130: 00003086 00000000 cafecace cafecace
  140: dda5b3eb 5c86dab9 00000001 9bd38db7 ...
  ```
  (0x130 = 0x3086, 0x138/0x13c = RDDM cookie; no file/line like WCN7850's ERRDBG2/3.)
- Report fields: `MhiPhase` `mhi-wait-ipcr-rx` (runs 1-2) / `mhi-open-ipcr20` (run 3), `MhiNtStatus` 0xC0000186.

## Tasks
1. **RDDM capture** (new mode or a flag in mode 5, e.g. `MhiRddm=1`): when EE becomes RDDM, follow Linux
   `mhi_download_rddm_image` / `mhi_rddm_prepare` (BHIe RX vector table, `BHIE_RXVECADDR/SIZE/DB`, RX status) and
   ath12k's coredump layout to pull the ramdump into common buffers (bounded size; the RDDM table header says how big),
   then write it to a file (e.g. `C:\peach-stage1\rddm.bin`) and log sizes/status. Provide a host-side script that
   finds the assert string / file:line / PC in the dump (search for the crash-info / "assert" / "err_fatal" records and
   ASCII), so the owner can read the reason.
2. **Diff against stock Android.** `..\..\live\wifi_android\` holds the stock bring-up trace (`seq.txt`, `android.txt`,
   PARF/GCC/clock captures, `dump.sh`). List every host action between chip power-on and mission mode, and right after
   AMSS (BAR/window writes such as SoC/WLAON/PCIE_SOC_GLOBAL_RESET, time-sync, MHI `MISC`/`TIMESYNC` registers, BHI
   boot args 0x284..0x294 which round 4 never wrote, clocks/regulators/GPIOs the cnss driver touches, PCIe ASPM/L1ss
   settings, RF/XO clock buffers). Mark which of these our path is missing and which could explain an assert within
   ~30 ms of AMSS. Implement the cheap, safe ones behind registry switches (default off) so the owner can bisect.
3. Same engineering bar: build with `build.sh` + `Package.ps1`, bump the version, safe failure, update `TEST.md`
   (runbook + interpretation table) and `PLAN.md`.
4. Create `wifi\drv\done6` with a short summary, last.
