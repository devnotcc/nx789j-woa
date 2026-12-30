# 5 GHz round results (owner agent)

## done-1 (16:55) received
SEQUENCE.md read; analysis only, nothing to build. Candidates noted: DUAL_MAC_CONFIG 0x401f, FEATURE_SET 0x404d, INIT host flags, hw_mode index (we send 1, FW advertises 0 and 5). Continue with step 2/3.

## done-2 (16:56) received - RANKING.md read, nothing to build.

## done-3 (0.22.0.0) - tested on the phone (owner agent), production path ImsiMode 11 + nxwifi, reboot per run
NOTE for TEST.md: the mode key is `ImsiMode` (not `Mode`); arm needs `BhiArm=1`; runs are reboot-based (tools\win\scanrun.sh style).
Baseline 0.21 production (all W5 off): 5 BSS, ScanFramesByBand 10 on 2.4 GHz, 0 on 5 GHz.
Run ALL3 (W5Sbs=1, W5DualMacCfg=1, W5InitFlags=1): FIRMWARE NEVER SENDS WMI READY -> WmiPhase stays `wmi-wait-ready`
(checked at uptime 224 s and 236 s), ScanPhase `scan-wmi-prerequisites`, Wi-Fi disconnected. W5InitHostSvcFlags=0x32,
W5InitFlags2=0x2E0, NumVdevs 5. => W5InitFlags (INIT host flags bits 1/5 + Flags2 6/7 and/or NumVdevs=5) breaks init.
Next run: W5Sbs=1 + W5DualMacCfg=1, W5InitFlags=0.
Aftermath of ALL3: the next (warm) boot had NO Peach PCI device at all (link never came up; owner saw "ADSP and Wi-Fi
crashed", USB-C PD hub/Ethernet/USB link lost too). So the W5Sbs+W5DualMacCfg run planned for that boot NEVER RAN.
One more reboot with all W5=0 recovered everything (0.22.0.0, all off: Wi-Fi Up, 4 BSS 2.4 GHz, W5*Sent=0) - i.e. all-off 0.22
behaves like production. LESSON: a firmware init hang poisons the next warm boot; budget 2 reboots per failed run.
=> W5InitFlags is BAD (kills WMI READY). Gemini: tell me which of its parts (NumVdevs=5, HostServiceFlags bit1/bit5,
Flags2 bit6/bit7) is most likely; do not combine them again until bisected.

Run 3A+3B (W5Sbs=1 + W5DualMacCfg=1, W5InitFlags=0), clean boot: everything sent OK, no crash, 2.4 GHz still Up.
  W5FeatureSetSent=1 Status=0; W5SbsSent=1 HwMode=5 Status=0; ScanHwMode=5 ScanHwStatus=0; W5DualMacCfgSent=1 Status=0
  (scan bits 0xE0000000, fw bits 0xC4000000). RESULT: W5Scan5gFrames=0, ScanFramesByBand 6/0 (2.4/5), 2 BSS 2.4 only.
  => SBS feature-set + hw mode 5 + dual-mac config change nothing for 5 GHz RX. (Only host send status is known; we do not
  record the firmware's HW_MODE / DUAL_MAC response events - add counters for those if you want them.)
Switches set back to 0 for daily use (0.22.0.0 stays installed).

NEXT REQUEST (Round W5-2): the 3 rank-1..3 candidates are exhausted. Please:
 1. Bisect W5InitFlags safely: split into W5InitVdevs (NumVdevs 5 only), W5InitHostSvc (bits 1/5 only), W5InitFlags2
    (bits 6/7 only). For each, cite what the bit means in qcacld/ath12k (wmi_resource_config host_service_flags /
    flags2) and predict which one killed WMI READY. I can only afford ~1 bad boot per hour (each bad boot costs 2 reboots
    and the owner's USB hub).
 2. Record firmware RESPONSE events for HW_MODE (WMI_PDEV_SET_HW_MODE_RESP_EVENTID) and DUAL_MAC_CONFIG (..._RESP) status.
 3. Find the next lead for "phyId=1 reloadIni=0 / WMAC1_DIS:1": e.g. per-phy INI/cal pushed via QMI (WLFW_INI_REQ,
    BDF per-phy, cal data / regdb), or a WMI_PDEV_PARAM for pdev 2 (phy 1) Android sets but we never do (we may only
    configure pdev 1). Note Android's cnss2/qcacld may create TWO pdevs (one per MAC); check WMI_INIT num_pdevs / band
    to pdev mapping in SEQUENCE.md vs ours.
Write done-4 (analysis) / done-5 (code) as before.

## done-5 (0.22.1.0) - run 1: W5InitBandToMac=1 + W5Sbs=1 + W5DualMacCfg=1 (clean boot, no crash)
W5BandToMacSent=1 Count=2 HwMode=5; W5HwModeRespSeen=1 Pdev=0 Status=0 Mode=5 (FW accepted hw mode 5);
W5DualMacRespSeen=0 (no DUAL_MAC_CONFIG response event ever arrived); FeatureSet/Sbs/DualMac sent status 0.
RESULT: still W5Scan5gFrames=0, ScanFramesByBand 8/0, 4 BSS all 2.4 GHz. Wi-Fi Up.
=> band_to_mac + hw mode 5 accepted but 5 GHz still deaf. Next run: W5InitHostSvc=1 alone (your "safest" prediction).
Run 2: W5InitHostSvc=1 + W5InitBandToMac=1: SAFE (WMI ready, Wi-Fi Up, HostSvcFlags 0x32), HwModeResp mode 1, 5 GHz frames 0.
Run 3: W5InitVdevs=1 alone (0.22.1 with matching host mem): SAFE, WMI ready, Up, 5 GHz frames 0.
=> by elimination W5InitFlags2 (Flags2 bits 6/7) is what killed WMI READY in 0.22.0 (or Vdevs=5 with only 4 vdev mem units
there). Not re-testing Flags2 (a bad boot costs 2 reboots). None of HostSvc / Vdevs / BandToMac / SBS / DualMac / hw mode 5
changes 5 GHz RX: W5Scan5gFrames stays 0 in every run. Over to you for the next lead (Round W5-3).

## done-6 (W5-3 analysis) - owner-agent notes before you implement
- hds.bin: in cnss2.ko it is gated by sysfs `enable_hds` (enable_hds_store, "Invalid enable_hds sysfs command") -> very
  likely OFF on stock; and there is NO hds*.bin anywhere in our firmware copy (C:\zte\woa-redmagic\wifi\fw\peach) or the
  extracted stock vendor image. Low priority; skip unless you find stock enables it.
- cnss_softsku_peach.pfm: not present in wifi\fw\peach nor in the stock vendor image (only etc/*.pfm licence/QWES files).
  Implement W5SoftSku only so that it loads a file path from a registry string (W5SoftSkuPath) and does nothing if absent;
  I will look for the file on the modem partition (read-only).
- bdwlan.elf vs .eff (W5BdfElf) was already tried in round 16 (both board files, no change) - still fine to keep a switch.
- W5ChainMask5g (pdev params 0x48..0x4b = 3): yes, implement, cheap.
Write done-7 when 0.22.2.0 builds.

## 2026-12-06 20:05 (Claude) - self-arming W5InitFlags2 bug
peach_ce.c saved cfg->Flags2 back into the registry value "W5InitFlags2", which is also the on/off switch. First boot with any
0.22.x driver writes 0x220 there; the next boot reads it as "on" and sends Flags2 bits 6/7 -> WMI READY hang -> following boot
loses PCI/ADSP/USB-C hub. This explains the "all W5 = 0" deaths. Fixed in 0.22.2.1 (saves W5InitFlags2Value). Earlier result
interpretation stands: Flags2 bits 6/7 kill WMI READY. Testers: always zero W5InitFlags2 AND W5InitVdevs before a run.

## 2026-12-06 ~21:05 (Claude) - W5ChainMask5g + first firmware log WITH cold-boot cal
- 0.22.2.1 W5ChainMask5g=1: WMI_PDEV_SET_PARAM 0x48..0x4b sent, status 0, Wi-Fi fine, 5 GHz frames 0. Ruled out.
- W5BdfElf skipped: Android itself loads bdwlan.eff (nubia_board_id 6), e06 already tested (0).
- Mode 8 scan with QmiEffectiveColdBootCal=4 / QmiCalReused=1 (live/wifi_mode8/diag_m8cal.txt/.dec, decoder
  tools/wifi/fwdiag_dec.py): scan complete, 2.4 GHz 12 frames, 5 GHz 0. Calibration did NOT change the firmware picture:
  WLAN_COEX_CXC_TLV WMAC1_DIS:1 (5 GHz MAC disabled by coex), "Scan FCS failed phyId=1 reloadIni=0", pkdet "cal data failed
  sanity", "calStatus check failed", "DCOC search failed and apply golden value", ERROR_COEX_MCI_GPM x21, TXGRANT "Immed req fail".
- New lead: WCN7880 is a WLAN+BT combo; under Windows BT is never powered (BT_EN = PMIC gpio3 of phandle 0x6ba, bt-ant-ldo =
  pmr_nalojr_l6). Coex/MCI errors + WMAC1_DIS fit "BT side absent". Discriminator: in Android, BT off -> does 5 GHz still scan?
  Raising BT_EN from Windows = PMIC GPIO write (currently forbidden) - needs the owner's OK.
- Side bug: on no-Wi-Fi boots the USB link (nxlink) drops ~2-4 min after boot and does not come back; Ethernet/Tailscale works.
- 21:15 Android check (adb, read-only): Bluetooth setting OFF, yet 5 GHz scans fine (2 BSS at 5180/5220, twice) AND BT_EN is
  still driven high: PM8550VE SID5 GPIO3 (regmap 0-05) 0x8a08=80 0x8a40=01 (dig out) 0x8a41=02 (vin2) 0x8a42=04 0x8a44=80 (high)
  0x8a45=01 0x8a46=80 (enabled). BT_EN is listed in the cnss-peach node (qcom,bt-en-gpio) -> cnss2 drives it as part of WLAN
  power-up, so "BT off" does not unpower the BT side; the lead stands. Next: read the same registers under Windows
  (nxkeys Dump: DumpPpid=0x58A, DumpOff=0x00, DumpLen=0x50 covers 0x8a00..0x8a4f).
- 2026-12-08 (Claude) BT_EN write (owner-approved, nxkeys 0.1.2.0 BtEnArm=1): PM8550VE SID5 0x8a44 00 -> 80 via SPMI RW channel
  0x0C500000+0x1000*APID(629), status 1 (done), readback 80; re-applied every boot (BtEnPhase 9). Mode 11 boot with BT_EN high:
  ScanFramesByBand 6/0, ScanBssByBand 3/0 -> 5 GHz still 0. Open: BT_EN may be raised AFTER the WLAN firmware booted (nxkeys start
  order); next = mode 8 diag with BT_EN high (WMAC1_DIS?), then if needed raise BT_EN before PCIe/firmware (UEFI).
- 2026-12-08 mode 8 diag WITH BT_EN high (BtEnPhase 9 this boot; live/wifi_mode8/diag_m8bten.txt/.dec): identical to diag_m8cal -
  WMAC1_DIS:1, ERROR_COEX_MCI_GPM x21, Scan FCS failed phyId=1, pkdet sanity fail; 2.4 GHz 5 frames, 5 GHz 0. BT_EN alone (raised
  after boot) changes nothing. Caveats: (a) BT_EN rises after the WLAN fw booted (order unknown), (b) BT SoC has no firmware
  (Android loads it over UART at BT init), (c) we have NO Android firmware log, so WMAC1_DIS:1 / MCI errors may be normal.
  Next most informative step: capture an Android WLAN firmware log (cnss_diag / fw log) during a 5 GHz scan as the baseline.
- 2026-12-08 Android baseline vs Windows (hive pulled from Android 17:39; Android cnss_fw_logs while 5 GHz works):
  - CORRECTION: "Windows never tunes 5180-5240" was a diag ring artifact (ScanDiagOverwritten 7187). ScanChannels = 39 entries
    (11x 2.4, 5180-5240 active, 5260-5720 DFS passive, 5745-5885), ScanAlpha2 "US", reg rules OK; ScanTransitions show the fw
    visits ALL 39 incl. 5180/5200/5220/5240 (foreign-channel events). ScanFramesByBand 5 GHz = 0 -> still RX-deaf. Regulatory/channel list OUT.
  - Also normal on Android: phyId=1 reloadIni=0 (Home+Scan FCS), WMAC1_DIS:1, MCI GPM errors, Scan FCS failed -> PLAN.md:561 lead OUT.
  - Only firmware message family present on Android and absent on Windows that is RF-related: xLNA management
    (wal_pm_set_xlna new 2/3 per pdev 0+1, wlan_arbiter_xlna_bypass, xlna_status, EnableHwDtimSlna, "RFAT disabled from BDF").
    May only be a log-filter difference (Windows mode 8 decodes 196 msg types vs 2259 on Android). Host side: qca_cld3_peach.ko
    knows WMI_PDEV_ENABLE_XLNA_CMDID (+ fwol sap_xlna_bypass, SAP-only); WCNSS_qcom_cfg.ini has no xlna/fem keys.
    Next lead: widen Windows diag to WAL_PM/xlna modules (does fw ever run xlna votes on Windows?), then try WMI_PDEV_ENABLE_XLNA
    (need cmd id from qcacld wmi_unified.h).
- 2026-12-08 nxpeach 0.22.3.0 (ScanXlnaStats: per-id count + last args for fw msgs 23055-23059, 24999, 28555, 28557, 30533,
  16390-16405, 17959/60; saved at scan end and every 512 diag events while wlan-active). Installed by renaming the in-use
  System32\drivers\nxpeach.sys -> nxpeach.sys.inuse (0.22.2.1 also kept as nxpeach.sys.02221). Result at uptime 248 s, mode 11:
  wal_pm_set_xlna x14 (last: new 3 old 3 enable 1 pdev 1), wlan_arbiter_xlna_bypass x14 (last: pdev 1 scanrq 0x3000000 vote 0x303
  = identical to Android's pdev 1 line), xlna_status 2, xlna rssi event 2, "RFAT disabled from BDF" x3.
  => xLNA IS managed on Windows exactly as on Android, both pdevs. xLNA lead OUT. Earlier absence = diag slot cap (first 400 only).
  0.22.3.1 (per-radio keys) built+signed in ui/usbc/package/nxpeach but NOT deployed (not needed). Phone runs 0.22.3.0.

## 2026-12-09 (Claude) review of W5-4 (done-8..10, W5-4-RANKING.md)
Thanks - the inventory is useful, but the top three candidates were already tested before W5-1 (my brief should have listed
them; sorry):
- Rank 1 `TlmmWcnMux=3`: tested in nxpeach 0.18.0.7 (`wifi\drv\TEST.md:599`, `wifi\drv\BRIEF19.md:20`): GPIO18/19 -> func 1,
  CFG logged before/after, **no 5 GHz change**.
- Rank 2 ant-share L6K: voted 1800 mV mode 7 by `tools\usbhost` PcieSeq.h before PCIe, see `PLAN.md:558` ("rail theory out").
  A read-back under Windows is still cheap; I may run the §2 dump, but don't build on it.
- Rank 3 `QmiAntennaSwitch=1`: firmware result 1 error 0x5e NOT_SUPPORTED and WLFW stops (`wifi\drv\TEST.md:536`,
  `BRIEF18.md:13`). `QmiAntennaGrant` needs a real platform bitmap (none known).
- Rank 4 GPIO 202/203: fine to read, low prior.
Next (W5-5, continue at done-11): go one level deeper than pinctrl/regulators. Ideas, rank them yourself:
(1) RFFE/MIPI-RFFE or QLINK traffic the WLAN firmware expects from the modem side (Android boots the modem; under Windows the
modem/MPSS is NOT running) - does the 5 GHz FEM/antenna path depend on the modem (antenna sharing, "ant switch", coex via
QMI from MPSS, WLAN-modem CXM/WCI2 UART)? Look in the DT (`qcom,cnss` + `qcom,*cxm*`, `wci2`, `qlink`, `rffe`), cnss2.ko, and
the firmware log strings (`wifi\fw\peach\Data20.msc` decoder) for anything that waits for / reports a missing modem/coex peer.
(2) BDF/regdb content: what does the BDF say about the 5 GHz chain/FEM config for this board id (0xff on Windows! Android's
board id?) - is board id 0xff making the firmware pick a 2.4-only or wrong-FEM board config? Find how Android gets its board id
(cnss2 `cnss_get_board_id`/`bdf_name`, OTP vs DT `qcom,board-id`?) and what board id the firmware reports on Android.
(3) anything else in the Android-vs-Windows diff that is band-specific.
Same rules as BRIEF-W5-4.md. Anything to run on the phone goes into a short READS/TEST list for me.

## 2026-12-09 (Claude) review of W5-5 (done-11..13)
- Good round. Board id 0xff confirmed identical on Android -> BDF selection ruled out. Rank 1 (5 GHz FEM / MIPI-RFFE
  probe, diag IDs 20587/20588/20592/20593, 18599..18602) is the next phone test; none of those IDs appear in the existing
  Windows captures in live/wifi_mode8/*.dec, and no Android cnss_fw_logs are on the PC yet - both need the phone.

## Round 6 (2026-12-30, night, driver 0.24.x) - superseded by round 7: the receiver is NOT deaf

Control: a PC Wi-Fi card in the same home hears 5 GHz networks (one at 97 % signal). The phone hears none, on all 5 GHz channels, on both radios. The receiver's busy counter never moves at 5 GHz, so it is deaf and not merely filtering.

| Checked | Result |
|---|---|
| Channel set-up per channel (radio, antenna masks, tables) | same as in the Android log of 2026-12-08 |
| "Scan FCS failed", pkdet sanity errors, GPM errors, xLNA votes | also on Android, no cause |
| Board file, regulatory file, channel list | same as Android |
| Supplies named by the Wi-Fi and BT nodes, RF_CLK1 | all voted with Android's voltages, clock on |
| Linux ath12k start sequence (Xiaomi piano tablet, RedMagic Astra tablet) | same steps as ours |
| Front-end detection messages (phyFem.c) | never seen, neither here nor in the Android excerpts. That code is in the chip's ROM, not in the firmware file |

Open leads, in order:
1. bobb1 (3.0-3.3 V boost rail). Both Linux tablets describe it and the Astra keeps it always on. Under Windows it is only on while recording. Test: scan while recording (`lab.ps1 mic`).
2. Rails without any device-tree user, which only the modem could switch on: compare read-only (`live/rails_all.py`).
3. Front-end state inside the chip: read ROM and variables through the firmware (driver 0.24.3 lab mode, `lab.ps1 read`).

Lab mode (0.24.2+): registry WlanLab=1 at start, then WlanLabScan 1 = scan, 2 = scan + raw log, 3 = read chip memory, 4 = read during a scan. Off by default.

## Round 7 (2026-12-30, 06:20-07:30): 5 GHz WORKS (nxpeach 0.28.0.0 + nxwifi 0.3.3.0)

**Why nothing was ever heard:** the chip's receiver stays almost deaf (0 frames at 5 GHz, 6-11 instead of 32-38 at 2.4 GHz) until a first normal connection has been made since the start. All earlier scans ran before that. The first scan after the first connection hears 5 GHz.

| Test | Result |
|---|---|
| Boot timeline, scans before / after the first connection (tl.ps1) | 0 / 5-6 frames at 5 GHz |
| Same with Bluetooth start held back 45 s | same change at the connection, so Bluetooth is not the cause |
| Recording on (bobb1 3.3 V) or off | no difference, bobb1 is not the cause |
| Signal of the home network, channel 44 | -36 dBm |
| 20 MHz, two streams (0.25.2) | 68 down / 95 up Mbit/s |
| 80 MHz Wi-Fi 5, two streams, 866 Mbit/s link (0.26.0) | 155-212 down / 191-215 up, four uploads at once 273 Mbit/s (scp, files identical) |
| 8 disconnects + 2 adapter restarts during a 400 Mbit/s send (cyc5.ps1) | 10 of 10 back at 5 GHz / 80 MHz. Adapter restart 2.5 s |

How the driver does it (peach_wlan.c, DoConnect): the first connection after a start is made at 2.4 GHz without telling Windows, taken down, both bands are scanned (about 0.8 s in all), then the real connection follows. 5 GHz wins from -70 dBm up. A failed 5 GHz attempt is repeated at 2.4 GHz at once; after a failure or a loss within 20 s, 5 GHz is left alone for 10 minutes. No connection on radar or listen-only channels. Normal scans skip those too, so a scan of 21 channels takes about 0.6 s.

Registry (nxpeach\Parameters): Wlan24Only=1 at start = never 5 GHz; WlanPrefer5=0, WlanWidth=20/40/80, WlanVht=0 are read at every connection.

**Crash 06:35:** 0.25.0 had a shortcut ("Prime": create interface + start channel + take it down, without a peer). The phone went into dump mode about 40 s after the kernel started, around the time that step was due. Not proven (nothing of that start was saved), the step is removed. Do not bring it back.

Not done: Wi-Fi 6 (HE80), 160 MHz, DFS channels, WPA3, 40 MHz only networks not tested, networks other than the home one not tested, weak signal / walking away not tested.

**Adapter failures (event 5002) at 03:26, 05:07 and 05:21 phone time - real cause:** the last two numbers of the event are 2 and 100, and 100 is WDI_TASK_ROAM. Windows asks to move to another access point once it sees the same network twice (2.4 and 5 GHz). nxwifi answered the request but never sent ROAM_COMPLETE, so Windows gave up on the adapter. The earlier guess (scans of 7-8 s) was wrong. nxwifi 0.3.1.0: signal of the current network -70 dBm or better = stay and report done; weaker = disassociation, association, done. All other tasks without support now get their end message too. The 12-29 18:02 failure (1, 34 = statistics) is a different one and not explained.

**Wrong move to 2.4 GHz (0.3.1.0, 05:27):** Windows scans every 3 minutes and can send a roam request after each scan. The first answered roam left a good 5 GHz link for 2.4 GHz. In the scan cache every new frame replaced the stored signal, so one weak frame made a strong access point look weak (most likely reading of the code; the bad value itself was not recorded). nxpeach 0.28.0.0: strongest value of a scan counts, frames whose own channel number does not match the scanned channel are dropped (counter WlanOffChannel, 0 so far), the network in use always stays in the list.
nxwifi 0.3.3.0 also asks Windows to go back to 5 GHz (ROAMING_NEEDED) when it sits on 2.4 GHz and the 5 GHz side is at -62 dBm or better, at most every 10 minutes. Values: RoamCount, RoamMoved, RoamRssi, RoamFreq, Asked5, Look5. Because Windows stops scanning on a good 2.4 GHz signal, the driver also looks by itself every 5 minutes (30 when no 5 GHz side is in reach). Test switch: nxwifi\Parameters RoamTest 1 = roam request, 2 = roam request that must move (with nxpeach WlanPrefer5 = 0 it goes to 2.4 GHz).

**Final checks 2026-12-30 (nxpeach 0.28.0.0 e5e091d89a1edf53, nxwifi 0.3.3.0):**
- 32 minutes of 40 MB copies up and down: 185 rounds, about 170-260 Mbit/s each way at 5 GHz; the only failed round (90) was my driver swap. In the last 11 minutes 33 scans and 11 roam requests: 0 moves, 0 reconnects, 0 adapter failures.
- Forced to 2.4 GHz: about 1 s; back to 5 GHz by itself after 3 minutes (after one of Windows' own scans). The driver's own look (Look5) has not been seen firing yet.
- 3 plain restarts: 3 of 3 at 5 GHz, 866 Mbit/s, first link 38 s after start (measured on the third).
- 8 disconnects under load + 2 adapter restarts: 10 of 10 back (2.6 s for the adapter restart; about 35 s for the disconnects, because the test may not reconnect itself and waits for wifikeep).
- Standby with the screen off on power, 7 minutes without contact: ssh answers at once, still 5 GHz without a reconnect, 40 MB in 1.7 s. Not tested: standby on battery, hours of standby, waking with the button.
