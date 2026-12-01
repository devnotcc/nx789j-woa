# Round 9: everything but TME-L is accepted. TME-L returns error 0x53. Get to FW_READY.

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done9` (last step, also if blocked).

## Verified on the phone, 2026-12-01 (your 0.8.0.0 + owner fixes 0.8.0.1 / 0.8.0.2, current source = base)
- 0.8.0.0 as delivered: IPCR channel 20 START timed out twice (no command completion). Cause: transport/ring DMA
  capped at 0xafffffff. **0.8.0.1** puts `PeachAllocateDma` (transport, images, dumps) back to 0xffffffff; QMI host
  memory keeps `QmiMemMax` 0xafffffff + 64 KiB alignment. => channel START OK again.
- **Memory response accepted, no assert** (segments at 0xa78f0000 / 0xa6f60000 / 0xa78e0000), MEM_READY, TARGET_CAP:
  result 0, chip_info 2/4, soc_id 0x40210200, fw version + build id; **no board_info TLV (0x11), no 0x22 OL-CPR TLV**.
- **0.8.0.2**: board id defaults to 0xFF when TLV 0x11 is absent (ath11k/ath12k behaviour) -> `bdwlan.eff`.
- Run without TME-L file: REGDB accepted (0x5ed6 bytes), BDF `bdwlan.eff` accepted (0x1e9d4), M3 `phy_ucode20.elf`
  status 0, AUX `aux_ucode20.elf` status 0, then **no FW_READY / FW_INIT_DONE within 20 s** (`wlfw-wait-ready`),
  firmware healthy (MHISTATUS 0x201, no RDDM).
- The owner extracted `/image/tmel_peach_20.elf` from the stock modem_a image (55016 bytes, sha256
  978CB036E8CC81FD2D4ADEF1E3415ED3917AC220E136EF5C3BA45D2FDA22BBBE; now in `..\fw\peach\`). Run with it: the TME
  request (0x5b) gets **result 1, error 0x53** (`wlfw-tme`, 13 ms after start); firmware stays healthy.

## Tasks
1. Explain error 0x53 for TME-L precisely (QMI WLFW error table, the Peach reference patch 0078, cnss2) and what the
   host must do first: PDC / power-rail votes (AOP QMP mailbox messages like cnss2's `cnss_aop_*`/PDC reconfig, RPMh
   votes, regulators), and in which order relative to MEM_READY / TARGET_CAP. The firmware sends no 0x22 TLV, so the
   votes must come from a static table (DT `qcom,...` properties in `..\..\dt\*.dts` for the wlan/cnss node, the
   Android trace `..\..\live\wifi_android\`, `ANDROID-ACTIONS.tsv`). List the exact messages/registers.
2. Implement the host side as safely as possible behind switches (default off): e.g. AOP QMP mailbox send from the
   driver (map the AOP message RAM / doorbell, documented addresses from the DT, bounded, read back acknowledgements),
   or document exactly what the owner's UEFI boot app should send before Windows (the owner can add it there; the
   boot app already does SPMI and RPMh TCS writes). Keep TME-L after the votes; keep the 0.8.0.2 behaviour otherwise.
3. If FW_READY can also be blocked by something else (no TME-L run waited 20 s after AUX), list candidates
   (e.g. QMI `wlan_cfg`/`ini` / caldata steps, a missing indication registration bit) and add logging.
4. Same bar: `build.sh` + `Package.ps1`, version 0.9.0.0, TEST.md runbook + interpretation, PLAN.md, then
   create `wifi\drv\done9` last.
