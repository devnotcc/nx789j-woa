# Round 7: firmware is STABLE in mission mode. Next: QRTR + QMI (WLFW) up to "firmware ready"

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done7` (last step, also if blocked).

## Verified on the phone, 2026-12-01 (your 0.6.0.0, mode 5, `MhiRddm=1`)
- **No assert.** With the RDDM BHIe RX vector programmed before BHI (BAR0 0x284/0x288/0x28c/0x294, exactly Android's
  +33.5 ms step), the firmware stayed in EE 2 / MHISTATUS 0x201 (M0, no SYS_ERR) for the whole 10 s IPCR window, and
  `MhiBhiAtEnd` shows no assert. `MhiPhase=mhi-ipcr-received`, `MhiNtStatus=0`, `MhiRddmPhase=rddm-not-observed`.
  Earlier runs without RDDM setup asserted 20-40 ms after AMSS every time, so **Peach requires a registered RDDM
  buffer**. Make that setup unconditional (no switch) from now on.
- IPCR 20/21 START ok, one RX packet: QRTR v1 HELLO from node 7 to (broadcast, ctrl port)
  `01000000 02000000 07000000 feffffff 00000000 14000000 ffffffff feffffff | 02000000 e31e0000 0a000000 00000000 00000000`.
  The host sent nothing back; the firmware just waited.
- Sleep clock (PMK8550 GPIO3) is now always enabled by the owner's boot app; keep assuming it.

## Tasks
1. New mode (e.g. `ImsiMode=6`, keep 5 as is) that continues after IPCR START:
   - QRTR control plane as the host node (Linux `net/qrtr`: reply HELLO, handle NEW_SERVER / BYE / DEL_CLIENT,
     send NEW_LOOKUP), keep RX buffers replenished, TX on channel 20 with proper completion handling.
   - QMI client for the WLFW service (service 0x45; follow ath12k `qmi.c` and whatever the Peach/Android trace and
     `..\..\live\wifi_android\` logs show for this chip): ind register, host cap, respond to the firmware memory
     request with DMA buffers below 4 GB (keep using the SMMU-shared KMDF common buffers; log sizes/types; bounded
     total), target cap (log chip id, board id, soc id, fw version strings), then BDF download (pick
     `..\fw\peach\bdwlan.<board id>` from the target-cap board id, document the naming rule; regdb if the firmware asks),
     M3/aux download if required (`aux_ucode20.elf`?), and wait for the FW-ready / "fw init done" indication.
     Stop there (no WLAN mode ON, no copy engines yet).
   - Log every QMI message (type, id, result, key TLVs) to the registry or a file, plus timings; bounded waits; never
     leave the chip mid-transfer on stop (keep the pinning rules).
2. Write down which firmware files must be copied to `C:\peach-stage1\fw\` with sha256 (TEST.md runbook +
   interpretation table), build with `build.sh` + `Package.ps1`, bump the version, update `PLAN.md`.
3. Short design note for the step after this (copy engines/HAL/WMI and the Windows network driver model: WiFiCx vs a
   simpler NDIS miniport for a first data path), scoped by effort.
4. Create `wifi\drv\done7` with a short summary, last.
