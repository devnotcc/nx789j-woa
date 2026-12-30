# Bluetooth on Windows (nxbt) - results

## Hardware (from live/piano.dts + Linux sm8750.dtsi / WyUEFI np05j)
- BT = UART on QUP2 SE6 (uart14) @ 0x00898000, GIC SPI 461, pins gpio24 CTS / 25 RTS / 26 TX / 27 RX, mux func 1 (qup2_se6).
- BT_EN = PM8550VE GPIO3 (raised by nxkeys 0.1.2 every boot), SW_CTRL = gpio18 (input), bt_rf_clk1 = RPMh RF_CLK1.
- Clocks (gcc-sm8750): vote 0x52010 bits 0,1,2,3 (wrap2 core/s_ahb/m_ahb/core2x) + 10 (s6); S6 CBCR 0x1E76C; RCG 0x1E77C
  (GPLL0_EVEN src 6, 7.3728 MHz = M/N 384/15625, 51.2 MHz = 64/375). QUP >= 2.5 -> UART oversampling 16.
- Firmware: brhbtfw20.tlv (rampatch) + brhbtnv20.bin / .bXX (NVM by board id). NP05J copies in
  refs/Project-WyUEFI/vendor/np05j-firmware/np05j-bluetooth; NX789J's own are on the bluetooth_a partition (not yet pulled).
- Windows side: inbox bthmini.sys binds hardware id MS_BTHX_BTHMINI and talks IOCTL_BTHX_* (bthxddi.h).

## nxbt 0.1.0.0 (2026-12-08, ui/bt/nxbt, signed in ui/usbc/package/nxbt) - NOT YET RUN ON HARDWARE
- Root bus driver, Mode 1 probe / 2 UART + EDL version test / 3 full (version, 3.2 Mbaud switch 0xFC48, rampatch TLV,
  board id 0xFC00/0x23, NVM with tag 17 IBS bit cleared + baud idx, logging off 0xFC17, HCI reset, BD addr 0xFC14).
- QUP2 BCM vote (QUP2/CN1/SN2/SH0/MC0/CN0/SH1/ACV) via RPMh TCS0 after an 8 s start delay (nxtouch uses TCS0 too).
- Child NXBT\BTHMINI + MS_BTHX_BTHMINI, polled RX (1 ms), H4 framing, event/ACL manual queues, no SCO.
- Phone scripts: scratchpad btinst.ps1 (devcon install, Mode param), btmode.ps1 (Mode + devcon restart).

## 2026-12-08 — chip setup complete, BthMini stalls in AddDevice

- nxbt 0.1.6: fresh-boot setup at 115200 now runs end to end:
  - version → rampatch (904 segments, patch 0x6D58 → 0x80AB) → board id (reads 0, falls back to brhbtnv20.bin) → NVM (56 segs) → reset → BD addr → `transport`.
  - The "last segment" CC error during rampatch download is spurious: the patch is applied anyway. The driver now skips the download if `BtPatchVer` already equals the TLV patch version (offset 20).
- The child PDO `NXBT\BTHMINI` (hwid MS_BTHX_BTHMINI) gets bth.inf/BthMini (KMDF + class extension BthCoreCx = bthport.sys).
  - Kernel-PnP ETW (ui/bt/etw/bt1.etl): BthMini AddDevice starts (807/1) and **never returns**; the PnP watchdog event 900 fires at 3000 ms.
  - No IOCTL_BTHX_* ever reaches the PDO. The last PDO IRP is QUERY_INTERFACE GUID_DEVICE_RESET_INTERFACE_STANDARD.
  - Every PnP query on the PDO: location, D3cold, IOMMU, extended address, device reset (all standard).
- Side effect: any later removal (`devcon restart`, driver update, OS restart) hangs forever and needs a forced restart (power + vol-down).
  - Rule: set Parameters\Mode=0 before any restart/update; turn Mode 3 on only once per boot.
- A live kernel dump of the stall (`MSFT_StorageSubSystem.GetDiagnosticInfo -IncludeLiveDump`) was taken to find the wait.
- Tooling: WinDbg cdb/kd unpacked (not installed) in C:\zte\tools\windbg\x64; symbols cache D:\symbols.
- **Root cause (live dump + kd, D:\nxdump):** thread 4.fdc is blocked in
  `BTHMINI!BthMini_PnpAddDevice → BthMini_SubmitIrpSync → WdfIoTargetSendIoctlSynchronously`.
  BthMini sends a synchronous IOCTL to the PDO during AddDevice, before the PDO has started.
  nxbt's PDO default queue was power-managed, so KMDF parked the request until D0. D0 can't come before start, so PnP deadlocks.
  - Fix in nxbt 0.1.7: PowerManaged = WdfFalse on the child default queue and on the event/ACL manual queues.
- **Second blocker:** `Fdo::EvtDevicePrepareHardware` (BthMini) requires these from IOCTL_BTHX_QUERY_CAPABILITIES:
  - `MaxAclTransferInSize >= 0x103` (clamped to 0x1000)
  - `ScoSupport == ScoSupportHCIBypass`
  - `MaxScoChannels == 1`
  Otherwise it fails start with STATUS_NOT_SUPPORTED (code 10, retried 6×). Fixed in 0.1.8.
- **WORKING 2026-12-08 (nxbt 0.1.9, Mode 3, 115200):** BthMini starts; bthport enumerates RFCOMM/PAN/LE/BRB children; bthserv runs.
  - Active BLE scan (C:\peach-stage1\blescan.exe, csc + WinRT): 144 adverts from 8 devices in 10 s, RSSI −101..−52 dBm.
  - Driver counters: 0 drops, 0 overruns, 0 stray bytes.
- A soft reboot keeps the chip powered (the patch stays resident, rampatch skipped). Normal restarts no longer hang.
- Open:
  - re-running setup on a chip that already reached transport (driver restart without a reboot) gets no answer at 115200 or 3.2M. A reboot recovers it.
  - 3.2 Mbaud switch is still unverified.
  - BR/EDR pairing and audio are untested.
- **PAIRING WORKS 2026-12-08:**
  - Classic inquiry finds "Xiaomi 13" (BR, −36 dBm).
  - `btpair.exe pair "Xiaomi 13"` did SSP numeric comparison and returned `Paired`; the user accepted on the Xiaomi.
  - SDP then created BTHENUM nodes: A2DP SNK, AVRCP, HFP HF, PBAP, PAN/NAP, OPP, SAP, GATT. ACL traffic was clean (0 drops).
  - Pairing must run in the interactive desktop session (pairit.ps1 → scheduled task, LogonType Interactive). From the ssh session (session 0), PairAsync returns AccessDenied without any ceremony.
  - Tools are in tools/win/phone: btpair.cs (list/pair/paired/unpair, polls IAsyncOperation because the split WinMetadata has no union Windows.winmd for AsTask), blescan.cs, btinst/btmode/bttrace/btetw.
  - Untested: actual A2DP audio. SCO/HFP voice needs the HCI-bypass SCO path, which isn't implemented: the ScoAddChannel IOCTLs aren't handled.
- **A2DP sink test 2026-12-08:**
  - a2dp.exe (AudioPlaybackConnection, run in the desktop session via a2dprun.ps1) opens the link to Xiaomi 13: `OpenAsync Success`, state Opened.
  - While music played on the Xiaomi: ACL steady at 74–111 kbit/s, 0 drops/overruns. That's UART-bound at 115200 (≈92–115 kbit/s max); A2DP SBC/AAC needs ~200–350 kbit/s.
  - **The 3.2 Mbaud switch is now the blocker for usable audio.** The phone also has no local Windows render endpoint (no codec driver), so nothing is audible on-device yet.

## 2026-12-08 — high-speed UART (0xFC48) investigation, nxbt 0.1.20–0.1.28

Result: **not fixed; driver now defaults to 115200** (`Baud` param default 0). Findings:

- Host side is fine: GENI UART is verified in loopback at 921600 / 2M / 3M / 3.2M / 4M, and the pads after a switch read sane (CTS low = chip ready, RX idle high).
- With the cold ROM chip (after a BT_EN cycle), `HCI 0xFC48 <idx>` behaves one of two ways, independent of the rate (0x0A / 0x0D / 0x11 / 0x0F):
  - the version reply had **no** leftover bytes (`BaudDrainBytes=0`) → the command is silently ignored (no CC at either rate) and the chip stays at 115200;
  - it **had** 4–8 leftover bytes → the chip goes mute at every rate (scan over 10 rates, 115200 included); recovering needs a BT_EN cycle.
- Holding RFR "not ready" or not, and waiting 10 ms or 300 ms, makes no difference: no CC ever arrives at the old rate.
- Skipping the check (Linux-style `BaudVerify=0`, straight into the TLV download) streams 12–637 segments and then the chip raises CTS for good. Up to that point there are 0 CTS toggles, so flow control never kicked in; the RX bytes are all 0x00 (i.e. the chip is still at 115200 and the "download" was garbage to it). Segment gaps (2 ms) and pad drive strength (2/8/16 mA) don't help.
- Working theory: the chip's UART reference clock isn't accurate enough in this state (its RF/XO clock may not be voted on under Windows, or a power-sequence rail is missing), so only 115200 works. That needs RPMh/PMIC investigation (not approved: PMIC writes are limited to BT_EN).
- Diagnostics left in the driver: TxStuck* (CTS level, FIFO, GENI status, stray bytes), CtsDeassert/Assert counters, DnldTxFailSeg, and the params BaudVerify / BaudRfr / BaudPreMs / SegGapUs / PinDrive.

## 2026-12-08 (later) — 3.2 Mbaud FIXED (nxbt 0.1.34–0.1.38)

Root cause: this SoC (chipset version 0x4021020000210200 = soc 0x40210200 / product 0x21 / ROM 0x0200, the "brh" part with the peripheral core) shares one UART between the BT core and a **peripheral core**. The UART speed belongs to the peripheral core. The stock HAL (android.hardware.bluetooth@1.0-impl-qti.so, reversed from nubia vendor blobs) never sends HCI 0xFC48 to these 4 chipset IDs. It runs `PeriPatchDLManager::PeriSocInit` first:
- **Baud**: non-HCI packet type 0x31 `31 00 F1 FF 02 02 <idx>` (idx 0x11 = 3.2M; 0x15 = 8M on some SoC types), 20 ms, then the host switch. Reply at the new rate: `34 00 FF 07 F0 01 01 F1 FF 01 02`.
- **ActivateSS(BT, 1)**: `31 00 F1 FF 03 00 01 01`. Reply `34 00 FF 06 F0 00 17 01 F1 FF`; status 0x17 = already active (the HAL skips the notification wait).
- **Arbitrate**: `31 00 F0 FF 03 08 00 00`. Reply `34 00 FF 08 F0 01 01 F0 FF 00 08 00`.
- **WakeUpSoC**: one `FD` byte, ACK `FC`.
After those, the BT core answers HCI at 3.2M. Rampatch (904 segments) and NVM (tag 17 idx 0x11, IBS off) download at 3.2M, and the driver reaches transport.
- The HCI_Reset after the NVM download sometimes gets no CC (2 of 5 runs). Recovery: send `FD`, get `FC`, retry. 5/5 runs reach transport.
- The power/clock investigation came up empty (read-only PMIC survey + cmd-db): RF_CLK1 (cmd-db clka1 → VRM 0x45000, PMK8550 clock periph 0x54) is on, and all BT rails are enabled at the DT voltages (S4D/S5F 876 mV, L2F 1.2 V, L3F 1.8 V, S3G 1.86 V, S7I 1.31 V). No PMIC/RPMh write was needed.
- Not reversed/needed so far: the peripheral firmware download (ConfigurePeriSoC: brhperifw20.tlv via opcode FFF0 subcmd 6 segments) and TME-L.
- Driver default is now Baud=0x11 with BaudPeri=1 (params: BaudPeri, PeriActivate, PeriArb, PeriArbFlag, PeriWake; fallback to 115200 is kept).
- Verified at 3.2M: BLE scan (168 adverts / 10 devices in 10 s), and the A2DP AudioPlaybackConnection to the Xiaomi 13 opens.
- A2DP under music (0.1.38): 274–413 kbit/s but 56 drops / ~30k stray bytes. Cause: UartRx popped every RX FIFO word even after the caller's buffer was full and discarded the overflow (harmless at 115200, lost bytes at 3.2M → parser desync). Fixed in **0.1.39** (never pop more words than fit).
- A2DP under music (0.1.39): **267–412 kbit/s, 0 drops, 0 overruns, 0 new stray bytes**. That's ~3–4× the 115200 ceiling and enough for SBC/AAC. The stream arrives, but the phone still has no Windows audio render endpoint, so nothing is audible yet.

## 2026-12-30: Bluetooth fully working (nxbt 0.1.45 + new driver nxhfp 0.1.6)

- **Why it did not start** (`bt-baud-no-answer`, radio missing): stopping the UART receiver left one word in the RX FIFO; every later reply was
  read shifted. Fixed in 0.1.43: `UartStopRx` drains the FIFO.
- **0.1.44**: idle mode. After 3 s without traffic it polls every ~16 ms (63 checks/s, was 522).
- **0.1.45**: call audio. Windows sends Enhanced Setup Synchronous Connection (0x043D) with codec 5 (mSBC in the chip), linear PCM, data path 1;
  nxbt sets both data paths to 0 (HCI/UART). Packets: 240 bytes every 7.5 ms = 16 kHz mono. Exchange with nxhfp over `\Callback\NxBtSco` (nxsco.h).
- **nxhfp** (ui/audio/nxhfp, notes there): headset microphone + call output.
- Tested with Sony LinkBuds S: music 260 kbit/s steady, also with Wi-Fi at full load; calls 0 lost packets (6 runs), Wi-Fi during a call
  152-161 / 209-215 Mbit/s; disconnect/reconnect 2x; Windows' Bluetooth switch off/on (earbuds come back alone in < 3 s); restart (headset ready 17.6 s
  after start); standby 7 min + power button; user confirmed music, call sound and own voice.
- Not tested: a new pairing from Windows Settings on this install, mouse/keyboard/controller (LE), headset buttons, two headsets, a 8 kHz-only (CVSD)
  headset, a real call program, long calls.
