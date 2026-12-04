# Round 19: first association. WPA2-PSK connect on 2.4 GHz (mode 9), then the first data frames.

Same rules as `BRIEF18.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing, never write real
SSIDs/BSSIDs/keys into files (also not in comments, tests, fixtures or logs you save), keep `owner` lines and `*.r*`
backups. Finish by creating `wifi\drv\done19` last.

## Owner changes since your 0.18.0.0 (current source = base; backups `peach_mhi.c.r18`, `peach_wlfw.c.r18`, `peach_bhi.c.r18b`)
- 0.18.0.1/.2 `peach_bhi.c`: restart diagnostics (`Rst*`), and in the PBL wait: PBL in SYS_ERR -> MHICTRL RESET and
  wait for it to clear (Linux `mhi_async_power_up`). Works: one reset, then a clean PBL in ~60 ms.
- 0.18.0.3 `peach_mhi.c`: **bugcheck fix**. `PeachMhiReinitialize` zeroed `Events[]` while `Exposed` stayed TRUE, so the
  second boot's first `WaitForStage` -> `DrainEvents` read `NULL->Read.Low` (0x1E at DrainEvents+0x9c). New `RingsLive`
  flag (set by StartController, cleared by Reinitialize) gates the drain/wake/M1 handling; `Exposed` keeps its cleanup
  meaning. Restart milestones in `peach_wlfw.c` use `FlushedDword` (ZwFlushKey).
- 0.18.0.4/.6 `peach_mhi.c`: **the first boot writes into the host BHIe image segments** (checksum at staging == first
  submit, differs at the second submit -> SBL BHI ERRCODE 0x303d). The firmware handle is duplicated at staging
  (`m->Firmware`) and the segments are re-read before the second-boot BHIe submit (`MhiRestageStatus`). Checksums kept
  (`MhiStagedImageSum`, `MhiBhie1/2*`).
- 0.18.0.5 `peach_bhi.c`: `QmiRestartPrep` bitmask with the ath12k_pci_sw_reset steps (WARM_SW_ENTRY, INT_ALL_CLEAR,
  BHIe vector clear, QFPROM), windowed via 0x3278. Not needed so far (runs pass with 0); keep, default 0.
- 0.18.0.7 `peach_bhi.c`: `TlmmWcnMux` (GPIO18/19 -> TLMM func 1 `wcn_sw_ctrl`/`wcn_sw`, as Android pinctrl). No effect.

## Verified on the phone, 2026-12-03
- **`QmiColdBootCal=4 QmiRestartMethod=1` now runs the full Android flow**: CAL (CAL_DONE 8.4 s) -> OFF -> global reset
  -> PBL -> BHI -> BHIe (restaged) -> SBL -> AMSS -> WLFW with `cal_done=1` + retained fw memory (`QmiCalReused=1`,
  `QmiHostCalDone=1`) -> WLAN_ON -> WMI -> scan-complete. Make this the default in mode >= 8 if you agree it is safe.
- 5 GHz is still deaf after calibration (12 frames, all 2.4 GHz; `pkdet cal data failed sanity` unchanged). We park 5 GHz
  as a side task (below) and go for a working 2.4 GHz connection now.
- 2.4 GHz works: the owner's AP (WPA2/WPA3 transition, 2437 MHz) is seen at -34 dBm, beacons parse.
- Note: in the second-boot runs the `ScanDiagText` records have **no raw args** (`bytes=20` with no hex words), unlike
  0.16.0.x. Please check why (diag arg capture after the restart path?) and fix.

## Credentials (already on the phone, never in files)
`HKLM\SOFTWARE\nxpeach`: `StaSsid` (REG_BINARY, raw SSID bytes, 1..32) and `StaPmk` (REG_BINARY, 32 bytes =
PBKDF2-HMAC-SHA1(passphrase, SSID, 4096, 32), computed by the owner). The passphrase is not on the phone. The driver must
never write SSID, PMK, PTK/GTK or any key material to the registry or logs; log lengths/status only. A BSSID may be kept
in memory only; log only its channel/RSSI.

## Tasks
1. **Mode 9 (`PeachConnect`)**: after the mode-8 bring-up (calibrated), scan, pick the strongest BSS whose SSID equals
   `StaSsid` and whose RSN IE offers WPA2-PSK (AKM 2) with CCMP pairwise/group, then connect as ath12k/mac80211 does
   for a WCN7850-class station:
   - STA vdev create/start/up on that channel (WMI_VDEV_CREATE (STA), WMI_VDEV_START_REQUEST, peer create for the
     AP, WMI_PEER_ASSOC after association, WMI_VDEV_UP with the AID/BSSID), the pdev/vdev params ath12k sets for STA.
   - Auth (open system) + assoc request (with our RSN IE: WPA2-PSK, CCMP, matching the AP's group cipher; supported
     rates; HT caps optional) through the firmware's mgmt TX path (`WMI_MGMT_TX_SEND_CMDID` with a DMA buffer, as ath12k
     `ath12k_wmi_mgmt_send`), and their responses through our existing WMI MGMT_RX path. Handle mgmt TX completion events.
   - **4-way handshake in the driver**: EAPOL-Key RX (data path: REO destination / the rings you set up in round 13-15,
     or whatever path the firmware uses for EAPOL to the host) and TX (TCL data ring or the firmware's EAPOL-over-WMI
     option if it exists for this firmware); PTK = PRF-384 (SHA1) from PMK, ANonce/SNonce, addresses; MIC (HMAC-SHA1-128),
     GTK unwrap (AES key wrap, RFC 3394). Use the kernel CNG (`BCrypt*` in ksecdd / `cng.sys`) for SHA1/HMAC/AES.
   - Install keys: `WMI_VDEV_INSTALL_KEY_CMDID` pairwise + group, then `WMI_PEER_SET_PARAM` authorize.
   - Registry results only: `ConnectPhase` (step names), `ConnectStatus`, `ConnectChannel`, `ConnectRssi`,
     `ConnectAid`, `ConnectAuthStatus`, `ConnectAssocStatus`, `Connect4WayStep` (1-4), `ConnectKeysInstalled`,
     `ConnectEapolRx/Tx`, `ConnectDeauthReason`, `ConnectFwEvents` (ids seen).
2. **First data**: once the port is authorized, send a DHCP DISCOVER (broadcast, our MAC) and count any DHCP
   OFFER/ACK received (`ConnectDhcpOffer`, never log addresses beyond "private/public"), then hold the link for
   `ConnectHoldSeconds` (default 30) counting beacons/data RX and checking for deauth/disassoc/beacon miss, then
   disconnect cleanly (deauth, vdev down/stop/delete, peer delete) so the chip stays healthy for the next run.
3. Side task, 5 GHz (no phone needed): list anything else in the Peach/WCN7880 host flow (cnss2 + qcacld/ath12k) that
   could leave 5 GHz RX deaf with TX working, now that calibration, regdb, BDF (eff/e06/elf, board id 6), country,
   MLO, antenna switch/grant, BTC modes, rails, TLMM wcn mux are excluded. E.g. the BDF `regdmn`/CTL "Rule NOT FOUND
   regDmn = 0" (which host input sets regDmn; `WMI_PDEV_SET_REGDOMAIN`?), `WMI_PDEV_SET_PARAM` items for xLNA/FEM, the
   CXC/WSI coex (`WMAC1_DIS:1`, `PAUSE:1`, `wsi_state(2)`) with no modem running, UWB coex (`uwb_bdf(4)`, status 10).
   Implement the cheap ones behind switches (default off).
4. Same bar: version 0.19.0.0, build + package, TEST.md (how to run mode 9, what each Connect* value means), PLAN.md,
   then `done19`.
