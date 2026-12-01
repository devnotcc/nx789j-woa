# Round 10: FW_INIT_DONE reached. Fix the flaky channel START, then CE/HTC/WMI up to WMI service ready

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done10` (last step, also if blocked).

## Verified on the phone, 2026-12-01 (your 0.9.0.0 on the owner's 0.8.0.2 base)
- Run with `QmiTmeContinue53=1`, `QmiQdssConfig=1`, `QmiCalIndications=1`, `QmiReadyWaitMs=60000`:
  TME-L outcome 4 (0x53, continued), REGDB 0x5ed6, BDF `bdwlan.eff` 0x1e9d4, M3 0, AUX 0, QDSS v2 0x1861 accepted,
  **FW_INIT_DONE 0x38** (3 indications), `MhiPhase=mhi-wlfw-ready`, `QmiNtStatus=0`, MHISTATUS 0x201, no RDDM.
  The only earlier run that reached the ready wait lacked QDSS and TME continuation and got no indication in 20 s.
- **Flaky:** IPCR channel 20 START timed out in 3 of the last 6 boots (0.8.0.0 twice, 0.9.0.0 once) with
  `MhiLastCommandCode=0`, `MhiEventCount=3`, one extra interrupt after the START doorbell and no command completion
  consumed (samples showed isr 6 -> 7 at ~729 ms, then nothing). Transport DMA was on the full 32-bit range in the
  0.9.0.0 failure, so it is not (only) the address cap.

## Tasks
1. Fix the channel START race: review the single-MSI ISR/DPC and event-ring processing (read pointer update, which
   event ring the command completion lands on, doorbell ordering, ring wrap, cache/barrier, interrupt moderation in
   the event context, missed edge while the DPC runs). Make it robust (re-scan both event rings on timeout before
   failing, bounded retry of the START command if the spec allows) and log enough to prove the cause next time.
2. Make the proven path the default in mode 6: TME continuation on 0x53, QDSS v2 config, CAL_DONE registration,
   60 s ready wait (switches may stay for turning them off).
3. New mode 7 after FW_INIT_DONE, following Linux ath12k for WCN7850/Peach (`ath12k_qmi_firmware_start`:
   WLAN_CFG + WLAN_MODE ON, then `ath12k_core_start`: CE pipe config from the QMI CE/service maps, CE source/dest
   rings in DMA memory, HTC connect over CE, HTC ready, WMI control service, **WMI SERVICE_READY / READY events**).
   Use the BAR0 window registers you already use; keep one MSI (CE interrupts polled or shared on vector 0 as ath12k's
   one-MSI mode does). Log the WMI service bitmap, MAC address(es), num of PHYs, HW mode caps, regulatory/country
   info, and the firmware's tx/rx descriptor limits. Stop there (no vdev, no scan yet). Bounded waits, safe stop,
   pinning rules as before.
4. Update `DATA-PATH.md` with the concrete plan for the Windows side after WMI ready (WiFiCx vs NDIS 6 miniport,
   which minimal subset gives a first scan, then connect with WPA2, then traffic), scoped by effort.
5. Same bar: `build.sh` + `Package.ps1`, version 0.10.0.0, TEST.md runbook + interpretation, PLAN.md, then create
   `wifi\drv\done10` last.
