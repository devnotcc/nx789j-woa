# Round 11: WMI SERVICE_READY received. Next: SERVICE_READY_EXT, WMI_INIT, WMI READY (MAC address)

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done11` (last step, also if blocked).

## Verified on the phone, 2026-12-01 (your 0.10.0.0, mode 7, first run)
- MHI START ok (rescan logic recorded it), WLAN_INI/CFG/MODE ON accepted (`QmiPhase=wlfw-wlan-on`, status 0).
- CE programmed (`WmiCeWindow 0x40000037`, last ring 4, ptr 0x1c), CE2 RX 4, CE1 RX 0. HTC ready: credits 2 x 0x880,
  max endpoints 5, connect result 0, WMI ep 2, HTT ep 1, max msg WMI 0xdb8 / HTT 0x7f8.
- **WMI SERVICE_READY (0x1) received**: `WmiBaseServiceReady=1`, `WmiPhyCaps=3`, `WmiRfChains=2`,
  `WmiMaxTxMsduDesc=0x100`, `WmiMaxFragmentEntries=6`, service bitmap captured (`WmiServiceBitmap`, `WmiFrames`).
- Then `WmiPhase=wmi-service-ready`, `WmiNtStatus=0xC0000186`, `WmiEventCount=2`, `WmiLastEvent=1`,
  `WmiServiceReadyExt=0`, `WmiNumPhys=0`, `WmiNumHwModes=0`, `WmiHostMemRequests=0`, MAC all zero; chip healthy
  (MHISTATUS 0x201, no RDDM). Full registry values are in the owner's capture; `WmiFrames` starts
  `03000000 3c000000 1400 2f02 80000000 88f475df ...`.

## Tasks
1. Find why the run ended with a protocol error right after SERVICE_READY (second event? parse of a TLV? an
   unexpected HTC/CE completion?) and fix it. Wait for / request SERVICE_READY_EXT and EXT2 as ath12k does (and the
   service-220 path you mentioned), parse PHYs, HW modes, MAC/PHY caps, host memory requests.
2. Implement what WMI_INIT needs for this chip (ath12k `ath12k_wmi_cmd_init`, host memory chunks from service ready,
   resource config, and the minimum DP/REO/HTT rings the firmware requires before it accepts INIT — keep them
   polled/one-MSI), send WMI_INIT, and wait for **WMI READY (0x2)**; log init status and the MAC address(es).
   Stop there.
3. Keep the START reliability counters; the owner will report statistics over several runs.
4. Same bar: `build.sh` + `Package.ps1`, version 0.11.0.0, TEST.md, PLAN.md, then create `wifi\drv\done11` last.
