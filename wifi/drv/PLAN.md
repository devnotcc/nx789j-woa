# NX789J Peach v2 bring-up

## Round 4 platform status

Windows starts the Peach function at segment 0, BDF `01:00.0`, with one native PCI MSI and two BARs. The owner's SID-programmed `UsbHostPeachV2m.efi` (SHA-256 beginning `36f91b70`) installs a one-shot MADT type-13 GIC MSI Frame and changes `PCI0._OSC` to decline native PCIe capability control. This selects the PCI.sys compatibility path for the hidden upstream port. The MSI Frame base is a per-boot NVS page below 4 GB. HAL uses address `frame+0x40` and MSI data 178. The DesignWare internal MSI receiver matches that address and routes data 178 to bank 5, bit 18. Upstream SM8750 names that bank's line `msi5`, DT SPI 146 / GIC INTID 178. A delivered event still needs confirmation.

The owner verified Code 0, message count 1, translated vector `0xA01`, PMCSR D0, PCI Command `0x406` and SoC version `0x40210200` in 0.3.1 mode 0. Earlier D3hot caused the BAR Unsupported Requests. Dropping all PCI interrupt requirements gave `0xC0000366` and substituting a line resource gave Code 12. The ITS control page caused WHEA `0x124`. The new driver keeps the native PCI requirements and leaves the MSI capability under PCI.sys. The Round 3 ACPI helper and the ITS path are historical experiments.

## Round 4 driver and BHI gates

| Gate | Evidence required |
| --- | --- |
| Mode 0 baseline | `memory-only`, both BARs, one granted MSI and `SocVersion=0x40210200`. No interrupt object or BHI attempt. |
| Mode 3 MSI connection | `native-msi-connected`, matching `Msi54` and `Dbi820`, MSI enabled and unmasked, `Msi58 & 0xffff = 178` and bank 5 bit 18 enabled/unmasked. The ISR acknowledges only bit 18 at DBI `0x86c`. A connected interrupt with zero events is a valid idle result. |
| Mode 4 first BHI transfer | Repeat the working route, then spend a persisted `BhiArm=1` once, while in PBL, D0 and bus master enabled. Program image address/size and BHI interrupt vector 0, then one nonzero 30-bit doorbell. Poll for at most 2 s with a DPC wakeup. Capture status class, execution environment, error/debug words and the before/after ISR and W1C counts. |
| Stop and evidence | Save the live results first. On an orderly D0 exit, request endpoint MHI reset and verify a return to idle PBL before restoring the BHI setup. An unverified reset retains the common buffer and DMA adapter so Windows cannot recycle pages while the device might still read them. Return to a fresh `pcie-once` boot before retrying. |

Mode 3 or 4 maps the hidden DBI page only after validating the assigned BAR configuration and Peach register access in D0. This board-specific mapping is outside the PCI function resources. Keep the root port hidden and do not combine this probe with another DBI owner or manual pokes. Mode 0 skips the DBI mapping. In every manual test, check the PCI endpoint is present before touching the PCIe register aperture. An access with PCIe0 off can hang the bus.

The BHI payload is the **first 512 KiB at file offset zero** of stock `amss20.bin` (6,869,056 bytes). Its first ELF is ARM32 and the first image's loadable segments fit inside that prefix. Stock `live/wifi_android/seq.txt` shows `IMGSIZE=0x80000`. ath12k sets `sbl_size` to 512 KiB for Fast Boot and the MHI loader copies the leading bytes into coherent DMA memory. PBL is already resident on the endpoint and uses BHI to fetch the SBL prefix. The stock writes at `0x284/0x288/0x28c/0x294` fit BHIE base `0x224` plus the RDDM RX-vector address, size and doorbell offsets `0x60/0x64/0x68/0x70`. The later BHIE TX write at `0x250` also fits that base. No crash-dump RX buffers, BHIE TX, event rings, QMI or WLAN firmware stages are programmed by this probe. [Linux MHI BHI and RDDM implementation](https://github.com/torvalds/linux/blob/master/drivers/bus/mhi/host/boot.c) · [ath12k MHI controller setup](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/ath12k/mhi.c)

The 512 KiB common buffer is allocated with a WDM DMA adapter for the actual PCI PDO, constrained below 4 GB and passed to BHI by its returned **logical address**. There is no IORT on the tested handoff. Stock Android supplies IOVAs and SIDs through its SMMU. A successful BHI status paired with PBL leaving for SBL is strong evidence that this transfer's address and firmware worked. An MSI/ack delta independently proves interrupt delivery. No progress or `BHI_STATUS=ERROR` can come from a missing DMA route, but can also reflect a firmware or PBL rejection. Correlate the logical address, status/debug fields, PCIe/AER and any SMMU/WHEA fault report before attributing an error to the SMMU. [Microsoft DMA common buffer API](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nc-wdm-pallocate_common_buffer_ex)

See [TEST.md](TEST.md) for the owner-only runbook.


## From probe to a station

| Stage | Implementation and exit condition |
| --- | --- |
| Platform validation | Record repeatable cold-boot BAR reads and granted messages. In a subsequent isolated probe, use a documented Peach event or an early MHI event-ring completion to show that a known device event increments the expected ISR and is serviced. Prove DMA separately using a bounded Windows-mapped range, completion and guarded buffers. Capture the controller MSI target, interrupt counts and SMMU faults. Resolve RC cutoff and power-loss behavior before enabling normal queues. |
| MHI boot | Derive exact reset, BHI/BHIE phase and buffer requirements from the matching ath12k MHI controller and NX789J stock logs. Implement Windows-owned context and event rings, bounded execution-environment / state polling and ordered teardown. Boot Peach v2 with `amss20.bin`; verify stock image metadata and any BHI/BHIE stage split. Require MHI mission mode, proven doorbells, reliable interrupts and recoverable timeout before starting WLAN services. |
| QRTR and QMI WLFW | Bring up the MHI control transport, QRTR discovery and a bounded QMI TLV client. Capture WLFW capability IDs including chip, family, SoC and board. Honor bounded memory requests and prove firmware-ready. Match board ID to the exact NX789J API-1 `bdwlan.eXX` using stock selection traces, and load board/calibration data, `regdb.bin`, v2 PHY/AUX ucode and any required M3/TME-L payload through their actual firmware paths. The in-tree Peach patch supplies PDC vote ordering and an API-1 board flow. Determine the exact phone's TME-L/M3 assets and permitted power-vote mechanism before trying them. The inventory lacks standalone `tmel.bin` and `m3.bin`; trace provenance instead of assuming the NP05J payloads are interchangeable. |
| CE, HTC and WMI control | Build CE rings with Windows DMA, use the Peach WCN7850 CE service routing and QCC2072-family register definitions, then implement HTC service negotiation and WMI command/event handling. Check service-ready extensions, regulatory state, radio/vdev create/start/stop, scan and asynchronous events before association. Compare firmware trace IDs with the matching Linux patches. |
| HTT and SRNG data path | Bring up the Peach QCC2072 data path and WCN7850 ring masks, including RX refill/REO, TX/completions, buffer ownership, cache ordering, interrupt moderation, and reset-safe drain. Map the measured vector allocation to MHI/CE/WAKE/DP. Patch 0078 expects 3/10/1/18 vectors. If Windows grants fewer, prove each shared-vector demultiplex path before using it. |
| WiFiCx station | Adopt the Microsoft WiFiCx plus NetAdapterCx client entry points. Expose one station and enforce regulatory limits before transmitting. Implement scan, WPA2-Personal association/key install, peer/vdev teardown, media status and packet queues. Exit on repeatable DHCP and bidirectional traffic on 2.4/5 GHz, followed by reconnect, surprise removal, cold restart and sleep/resume testing. [Microsoft WiFiCx client guide](https://learn.microsoft.com/en-us/windows-hardware/drivers/netcx/writing-a-wificx-client-driver) |

Use patch 0078 and the matching upstream ath12k tree for register layouts, firmware protocol definitions and wire sequences. The older local GKI is useful for MHI/QRTR context, while its baseline PCI code is insufficient for Peach. The probe implements the documented register behavior in new Windows code. Before importing future code, check SPDX and provenance per file and per patch. Upstream ath12k PCI sources use BSD-3-Clause-Clear, but Linux MHI, QRTR, PCI, dma-mapping and mac80211 code have separate licenses and kernel dependencies. Retain applicable notices and reimplement platform-facing pieces against WDF and WiFiCx. Keep proprietary firmware local. [Upstream ath12k PCI source](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/ath12k/pci.c) · [Project-WyUEFI Peach patch series](https://github.com/tanaiporserver/Project-WyUEFI)

The shorter built-in route would be a vendor Windows ARM64 package for `17CB:110E` with explicit Peach v2 support and matching board/firmware assumptions. The local package search found no public exact match, while the Qualcomm `17CB:1107` package is for WCN7850. INF editing alone cannot supply the observed Peach window register, firmware, interrupt and data path differences. WDI is in maintenance mode and would still require the same hardware and firmware port. For immediate network access, the existing USB host path already demonstrated RNDIS during the successful PCIe boot in the repository's root `PLAN.md`. [Exact Microsoft Update Catalog query](https://www.catalog.update.microsoft.com/Search.aspx?q=PCI%5CVEN_17CB%26DEV_110E) · [1107 Qualcomm ARM64 package](https://www.catalog.update.microsoft.com/ScopedViewInline.aspx?updateid=d8265830-14dc-43bb-9a44-33e654974577) · [Microsoft WDI guide](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/wireless-networking2)

Allow roughly 2–6 weeks for repeatable MSI, DMA and firmware-ready, then 6–12 more weeks for a first useful Windows station with one experienced engineer and regular access to owner test logs. EL1 access to ITS, shared SMMU policy, board/calibration and TME-L matching, resources below the requested vector count, and PCIe low-power recovery can extend that range substantially.

## Round 5

The exact `PCI\VEN_17CB&DEV_110E` search returned no Microsoft Update Catalog results. The Qualcomm ARM64 catalog entry and the OnePlus Open working `qcwlanhmt8380` notes both list `17CB:1107` for WCN7850. The Dell Snapdragon ARM64 package found in the OEM search is labeled FastConnect 7800. The search did not identify a public matching INF. [Exact catalog query](https://www.catalog.update.microsoft.com/Search.aspx?q=PCI%5CVEN_17CB%26DEV_110E) · [ARM64 1107 catalog entry](https://www.catalog.update.microsoft.com/ScopedViewInline.aspx?updateid=d8265830-14dc-43bb-9a44-33e654974577) · [Dell ARM64 WLAN package](https://www.dell.com/support/home/en-us/drivers/driversdetails?driverid=dtkvm)

Mode 5 stages BHIe from the same open stock firmware file used for BHI. The stock Android sequence at 0.1817 through 0.1824 s configures context and event doorbells, requests M0, and later submits a `0xd0`-byte BHIe vector table. Thirteen 16-byte entries match the tail after the BHI prefix. Linux MHI likewise requests M0 before the SBL work submits BHIe. Mode 5 uses the ath12k WCN7850 two-ring layout with both event rings on vector zero. The stock Android trace advertises four rings. The smaller two-ring configuration is an assumption for the IPCR-only experiment. [Linux MHI READY transition](https://github.com/torvalds/linux/blob/master/drivers/bus/mhi/host/pm.c) · [Linux MHI firmware loading](https://github.com/torvalds/linux/blob/master/drivers/bus/mhi/host/boot.c) · [ath12k channel and event ring configuration](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/ath12k/mhi.c)

The experiment checks the owner's shared UFS SMMU entry before mode 5 can submit DMA, then watches READY, SBL, M0, BHIe completion, and AMSS. It starts channels 20 and 21 and records the first received IPCR buffers during a bounded wait. Device-visible pages stay pinned when the fresh PCIe reset is the only proven way to revoke DMA ownership. See TEST.md for the owner procedure.

### Round 5 local verification

The 0.5.0.0 SYS was built as native ARM64. Inf2Cat completed with no errors or warnings and both the SYS and CAT were signed with the existing NX789J test certificate. The catalog CMS signature checks cryptographically. Windows trust-policy verification reports the lab root as untrusted on the build host. The MHI capture decoder passed a local test with one synthetic sample and one synthetic payload. No endpoint tests were run.

| Packaged file | SHA-256 |
| --- | --- |
| nxpeach.sys | 0723D2C724E35F42E71F47ABB5BBDC64A5222665FC3968A00670AE44865FB0AE |
| nxpeach.inf | 249FAD46BF16E0A4A5CCBA64698BDE214CAFEAA39342BC8A2B7211DF1F34FA96 |
| nxpeach.cat | 85DF91B0472F4885969A15E29F178AD285D89AD5D9907F1D575FAE70CB4991A0 |

## Round 6

The endpoint reached AMSS and sent a QRTR HELLO, then asserted to RDDM within 20–40 ms even in a run that had issued no IPCR START. The PMK8550 GPIO3 change did not prevent that failure. Register diagnostics alone do not identify the assert reason.

Version 0.6.0.0 prearms BHIE RX before BHI TX when MhiRddm=1. The stock 15-entry RX table and Peach DT size agree on a 7.5 MiB cap. The driver waits for natural EE 3 and matching RX completion, saves a local raw dump, and preserves the 0.5.1.0 owner BHI snapshot. The decoder treats a named Q6-SFR member as the first source for the reason and labels raw ASCII hits as candidates.

See [ANDROID-DIFF.md](ANDROID-DIFF.md) and [ANDROID-ACTIONS.tsv](ANDROID-ACTIONS.tsv) for the trace comparison. Safe controls isolate RDDM prearm, the stock event-ring count and no-IPCR AMSS observation. A separate read-only option samples vendor MHI registers. The roles of BAR0 0xa34/0xa3c, exact RF/XO votes and post-AMSS platform handshake are still open. TEST.md contains the owner procedure.

### Round 6 local verification

The ARM64 build and Inf2Cat completed with no errors or warnings. The SYS and CAT CMS signatures verified against the existing NX789J test signer. Windows trust-policy verification reports the lab root as untrusted on this build host. Synthetic decoder cases covered a Q6-SFR record crossing a 512 KiB boundary, a truncated member, raw string matching, an overflowing declaration and an empty payload. The collector decoded a synthetic schema-6 registry report. The live assert reason remains pending the first owner-captured ramdump.

| Packaged file | SHA-256 |
| --- | --- |
| nxpeach.sys | 9AF92291B0BD45CF65A6BF1659FAFBDA88A5855EDE71415103CB7A0B7F8EB737 |
| nxpeach.inf | F33AEF87CFE8A24C8589812692F9EBD814B88EEF396FD6BE2E177C83898A3358 |
| nxpeach.cat | 9EC413A03A8CF3430445BA137D4CB778E4DD3ECD1A09BD4D9DBE9E1EA0279C0A |

## Round 7

Mandatory RDDM RX prearm now covers both mission-mode diagnostics and WLFW. The owner's round-7 result showed no SYS_ERR for the entire 10-second test once RX vectors were registered and proved the first QRTR HELLO. Mode 6 continues with the active QRTR node, confirmed RX acknowledgement, bounded MHI rings, WLFW registration, capabilities, dynamic memory, REGDB/BDF, conditional AUX and the terminal ready indication. The first owner mode-6 test still needs to confirm service discovery and its actual QMI responses.

WLFW TLV IDs, packing and download order were derived from the Qualcomm service definitions, ath12k and the local Peach reference patch. The stock Android MMIO capture shows the IPCR doorbells after AMSS, but does not contain its QMI data. The implementation uses a single QRTR peer, node 7. It saves the instance the endpoint actually announces and adopts that service's port after the HELLO exchange. The BDF selector uses the target-reported board ID; missing board data fails explicitly. The MHI address aperture covers transport buffers. The firmware-managed allocations use sub-4 GiB common buffers and the same verified SMMU domain.

Peach patch 0078 uses firmware-directed PDC votes and TME-L before REGDB/BDF and has separate M3 and AUX loaders. Mode 6 logs the PDC TLV, can send an exact TME-L or M3 file if supplied, and uses the stock AUX v2 file when advertised. The available inventory has no verified TME-L or M3 assets. Reaching firmware ready on this phone remains unverified. [Qualcomm WLFW service definitions](https://android.googlesource.com/kernel/msm.git/+/7bbb67403d95f83d95e0ea464f972f247475d0d4/drivers/net/wireless/cnss_utils/wlan_firmware_service_v01.h) · [ath12k QMI client](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/ath12k/qmi.c) · [Linux QRTR](https://github.com/torvalds/linux/tree/master/net/qrtr)

[TEST.md](TEST.md) contains the owner procedure and stock asset hashes. [DATA-PATH.md](DATA-PATH.md) describes the next driver milestone.

### Round 7 local verification

The ARM64 build and Inf2Cat completed with no errors or warnings. The SYS and CAT CMS signatures verified against the NX789J test signer. Windows trust-policy verification reports the lab root as untrusted on the build host. A mock executed the WLFW implementation through HELLO and lookup, interleaved memory indications, capability parsing, REGDB, a two-segment BDF upload, AUX and FW_INIT_DONE. It also checked malformed QMI and an unsupported memory type. A synthetic registry report exercised the collector and all 66 stock firmware hashes matched TEST.md.

| Packaged file | SHA-256 |
| --- | --- |
| nxpeach.sys | F0D85D019D7E1BB998472693AA12BE76123DFB5184520A3365896E2442FEFDBB |
| nxpeach.inf | 0D3B13C767A8AFB4601F374FF1AF2F91F488C2177EC58150626C8D925D72F99D |
| nxpeach.cat | 770E53F955D9B9CBB8234884C67DA49482A179344EA6C0F902174244A8C77CAB |

## Round 8

0.8.0.0 builds on the owner's 0.7.3.0 whitelist, full 32-bit MHI window and low transport DMA ceiling. The mode-6 client accepts one delayed allocation cycle and a firmware-proposed replacement layout, with independent WLFW address-ceiling and base-alignment options. Unpublished common buffers are freed on the first failure. Published buffers stay pinned with the existing stop rules.

Both captures contain a twelve-entry RDDM table. Q6-SFR and the signed local AMSS ELF identify line 1073 as a nonzero return from the CALDB mapping helper. Both captures preserve the type-4 descriptors with unaligned high addresses. The helper body and the exact rejection condition are unavailable. The comparison and allocation evidence are in [WLFW-MEMORY.md](WLFW-MEMORY.md).

Stock import manifests identify this platform's M3 input as phy_ucode20.elf, now preferred by the driver. The verified matching TME-L target file remains unavailable in the NX789J inventory. Target-cap PDC handling and the TME/M3/AUX downloads occur after successful memory negotiation in the Peach reference.

### Round 8 local verification

The ARM64 build and Inf2Cat completed with no errors or warnings. The SYS and CAT CMS signatures verified against the NX789J test signer, whose root is untrusted on the build host. The WLFW mock reached firmware ready in direct, allocation-triggered delay and forced-delay runs. It covered a replacement request arriving before the empty response ACK, the expected QMI failure with error zero, alignment padding and partial-allocation rollback. The collector decoded both memory attempts from a synthetic report. The RDDM decoder parsed both real dumps directly from the read-only capture paths. The adjusted allocation strategy has yet to run on the phone.

| Packaged file | SHA-256 |
| --- | --- |
| nxpeach.sys | 77765613D72CFE6352FC9C2024441BE71563DD6454D8A4A2A89838D83C575575 |
| nxpeach.inf | 6FA25F5EC73ADE5F8D8267829F2496F257025E2683DFCC99BD5D409D43567AE3 |
| nxpeach.cat | E1626FFF281215E48B109A219DBC02EA4400F6D56E6BA09592D76244383C1DAE |

## Round 9

The owner's 0.8.0.2 fixes are the base for 0.9.0.0. Full 32-bit transport DMA restored IPCR channel 20 START, and the separately capped, 64 KiB-aligned WLFW allocation reached MEM_READY. With no board-info TLV the driver selects `bdwlan.eff`. The owner observed REGDB, BDF, M3 and AUX acceptance with healthy AMSS but no firmware-ready indication over 20 seconds. The stock TME-L ELF is now available and reproduces QMI result 1, error 0x53.

The merged stock DT and the captured boot's DTBO 18 establish four S5F AOP messages. The boot app already programs the active RPMh rails. [PEACH-PDC.md](PEACH-PDC.md) specifies the static vote handoff in UEFI, the exact mailbox endpoint and bounded acknowledgement sequence. Windows leaves platform mailbox ownership with the boot firmware. TARGET_CAP returned no dynamic OL-CPR input. The first owner boot comparison will establish whether the static votes affect TME-L.

Mode 6 keeps strict TME handling by default. Opt-in controls allow continuation after the exact hardware-restricted response, a QDSS v2 upload after AUX, CAL_DONE registration and a bounded longer wait. The collector reports original QMI result/error, outcome, registration status, calibration and QDSS indications and wait timing. [TEST.md](TEST.md#round-9-tme-l-and-firmware-ready) lists the controlled trials and asset hashes.

The ARM64 build and Inf2Cat completed with no errors or warnings. The SYS and CAT CMS signatures verified against the NX789J test signer. The WLFW mock passed the existing memory cases, strict TME failure, continuation on exactly result 1/error 0x53, rejection of a different error when enabled, and two QDSS segments followed by FW_INIT_DONE. A synthetic report exercised the collector. The UEFI specification and FW_READY remain untested on the phone.

| Packaged file | SHA-256 |
| --- | --- |
| nxpeach.sys | D8BD428D513FBFAC87D7C09CD97ED1651D88ADDF436216FD3EB7496F09A23A61 |
| nxpeach.inf | 858AC5A1D6575A1D379DE0FBDC1B0499A85B5E4508C3B62F8B168A611C147BB1 |
| nxpeach.cat | 1D07A28E7C1DA9181E1139F0ABCC3190FAD51EAA29A6AF7CF16EF392937803BD |

## Round 10

The owner got WLFW FW_INIT_DONE through TME continuation on 0x53, CAL_DONE registration and QDSS v2 upload. 0.10.0.0 defaults to that path with the 60-second ready wait. The memory negotiation and single MSI remain the base from the successful run. Three of the last six preceding boots timed out during channel 20 START, one with unrestricted 32-bit transport DMA.

The ISR schedules a DPC even when the sole MSI's receiver latch is already clear. The DPC wakes the worker, which remains the exclusive consumer of device-owned MHI events. It uses a bounded repeat sweep when progress or an interrupt races the scan, and polls all posted rings at the START deadline. The command doorbell is posted-write flushed. After a deadline it can re-ring the same producer pointer once if the command RP is still at the original slot in AMSS/M0. It keeps scanning briefly when the device already advanced the command RP. No new START is submitted. The new trace shows command and event context cursors, raw next TREs, ISR/ACK/DPC counts and the completion ring. Hardware still needs to show which part of the intermittent failure this resolves. [Linux MHI command reference](https://github.com/torvalds/linux/blob/v7.1/drivers/bus/mhi/host/main.c)

Mode 7 waits for WLFW event 0x38, sends WLAN_INI, WLAN_CFG (target CE, service map, CE shadow v3) and WLAN_MODE mission mode. The Peach v2 profile maps the QCC2072 CE registers through BAR0 selector 0x37. The stock Android trace at `live/wifi_android/trace.txt:11990` onward corroborates that selector, CE bases, ring-size encoding and enable bits. CE0/3/4 source and CE1/2 destination/status rings use separate common-buffer allocations and polled completions. All published CE pages stay pinned. HTC negotiates HTT then the WMI endpoint and sends setup complete. WMI captures SERVICE_READY/EXT/EXT2, service bitmap, PHY/HW mode and regulatory TLVs, and parses final READY/MAC if received.

The mode-7 package stops at `wmi-init-prerequisites` after service readiness if no final READY event arrives. The missing implementation is QCC2072 datapath startup before WMI_INIT, including WBM link ownership, cookie setup, common and REO destination rings, and the WMI negotiated memory/resource payload. Linux calls the common DP setup before starting HTC and configures per-device REO before WMI_INIT. This run establishes a control-transport test point while those DMA prerequisites are implemented and validated. No vdev or scan commands are sent. [Linux startup order](https://github.com/torvalds/linux/blob/v7.1/drivers/net/wireless/ath/ath12k/core.c) · [Round 10 runbook](TEST.md#round-10-start-reliability-and-mode-7) · [Windows station plan](DATA-PATH.md)

The ARM64 build and Inf2Cat completed with no errors or warnings. The local MHI fixture covered either event ring, missing interrupts, ring wrap, a deadline-boundary completion, one same-WP re-ring, and a consumed command that never completed. The WLFW mock verified default switches and MODE ON after INIT_DONE. The CE mock exercised ring registers and shadow doorbells, HTC connection responses, WMI service events, a synthetic READY/MAC event and malformed input. Synthetic collector reports decoded the new sections. Phone behavior and final WMI READY remain unverified.

| Packaged file | SHA-256 |
| --- | --- |
| nxpeach.sys | CD6AAA23CAC3C5BB03B8752574E94DC409F5EE93F3A04665B0B480431F750010 |
| nxpeach.inf | CBAFE64D69A4003A16AC11ACF480F998C46B3421859AAFFEBF89A05DAA08F5F6 |
| nxpeach.cat | 87C7046594B78D04AA088FAB1B544D0B9E8640D59D0B40222ACF46E71FB6370E |

## Rounds 11 and 12

The owner's first 0.11.0.0 mode-7 run reached WMI READY with init status zero and MAC `00:03:7f:12:31:7c`. Both SERVICE_READY extensions arrived, the QCC2072 DP and pdev rings were published, CMEM was `0x113000`, and the target requested zero WMI host-memory chunks. The capture summary reports ten WMI events. The available files identify the base SERVICE_READY (`0x1`), its extensions (`0x4009`, `0x4022`), READY (`0x2`), and the last event (`0x1d021`). They lack the full event stream and the payload of `0x1d021`. Its group is WMI MISC. The code records the ID, size and first TLV in mode 8 without assigning a vendor-specific meaning.

0.12.0.0 preserves the mode-7 boot path and adds `ImsiMode=8`. It selects the advertised DBS profile for WCN7850's single SOC pdev, applies the reference dynamic-bandwidth parameter, and uses the returned firmware channel rules. The default uses the firmware's current domain. An owner-supplied country override is optional and requires a matching firmware result before it is used. It programs a 2.4/5 GHz scan list, creates STA vdev 0 with the WMI READY MAC, and issues one scan with a wildcard SSID on active channels. DFS, no-IR, indoor-only and world-domain channels are passive. The host deadline is 10 seconds and requests STOP if the scan may still be in progress. Vdev deletion follows even after scan failure when MMIO/transport still permit it. The existing published-DMA retention rules apply.

The CE worker captures matched scan transitions and processes beacons and probe responses carried by WMI management RX. `ScanBss` stores up to 32 entries keyed by BSSID and frequency, and `ScanList` is the readable REG_MULTI_SZ. Diagnostic event IDs, per-PHY country/domain rules and planned/observed frequencies accompany the results. The owner run will establish whether Peach emits the required regulatory rules and management frames on this path. [ath12k scan and regulatory reference](https://github.com/torvalds/linux/blob/v7.1/drivers/net/wireless/ath/ath12k/mac.c) · [Round 12 runbook](TEST.md#round-12-first-sta-scan) · [WiFiCx plan](DATA-PATH.md)

The ARM64 build and Inf2Cat completed. Both CMS signatures verified against the NX789J test signer. The local scan fixture exercised both regulatory wire formats, DFS and world passive policy, missing regulatory data, STA/scan command layout, WPA2 management frame parsing, duplicate BSS handling and timeout STOP/delete. The collector fixture decoded regulatory, scan-transition, event and BSS records. MHI and WLFW mocks passed, including the mode-7 and mode-8 handoff from WLFW. No phone run was performed for 0.12.0.0.

## Round 13 HTT RX before the first scan

The owner's 0.12.0.1 changes select the DBS request when the advertised hardware modes are SINGLE and DBS_OR_SBS, and accept REG ext rule TLV `0x260`. They reached START_SCAN and foreign-channel transitions in US, but WMI delivered no management frames. Version 0.13.0.0 keeps both changes and adds HTT initialization after SET_HW_MODE and before the mode-8 scan.

- Mode 8 requests HTT version on the negotiated endpoint, requires major 3 with a three-second deadline, and uses CE4 for outbound control. The CE, HTT and DP receive paths run under the existing polled single-MSI path. Local status and counters record CE transport and the version response.
- The QCC2072 reference uses six HTT-managed rings with the WCN7850-style receive profile. These are the common SW-to-SW RX buffer refill ring, two MAC RX buffer rings, one RXDMA error destination ring, and two monitor status supply rings. The existing REO destination, REO exception and WBM RX release rings are programmed by the host HAL. The ring commands leave MSI and the response-required bit clear. [ath12k ring setup](https://github.com/torvalds/linux/blob/v7.1/drivers/net/wireless/ath/ath12k/dp_rx.c) [ath12k HTT encoding](https://github.com/torvalds/linux/blob/v7.1/drivers/net/wireless/ath/ath12k/dp_htt.c)
- The common ring receives 2,048 initial 2 KiB data buffers. Each monitor status ring receives 1,023 initial buffers. Data buffers are reposted only after a checked completion matches both the current cookie and the DMA address. The driver counts and consumes RXDMA error descriptors without reclaiming WBM link chains. Monitor status buffers stay pinned during the one scan. This diagnostic can exhaust those finite pools on a busy run.
- Each MAC gets the reference BAR/data filter and the default PPDU statistics subscription. WMI MGMT_RX and validated raw/native 802.11 beacon and probe-response frames from REO use the same BSS parser. `HttMgmtMirror=1` explicitly requests fast-path beacons and probe responses for a separate diagnostic run. The default follows the QCC2072 filter, which leaves fast-path management-type bits clear. [QCC2072 filter](https://github.com/torvalds/linux/blob/v7.1/drivers/net/wireless/ath/ath12k/wifi7/dp_rx.c)

The WMI review found that ath12k uses firmware regulatory events and sends the channel list without a dedicated per-command ACK in its ordinary update path. Its deferred regulatory-update path waits for scan state before sending. The Windows driver already verifies optional country overrides against the reported domain and waits for a matching scan START event. The regulatory capture establishes the default US response, so mode 8 keeps that domain. Linux sets PMF QoS, dynamic bandwidth, and ARP access category in its MAC start path. Mode 8 keeps dynamic bandwidth and leaves the PMF QoS and ARP settings at firmware defaults for this unassociated scan. Linux creates a STA vdev if needed and starts the hardware scan without VDEV_START or VDEV_UP. The owner captured a successful START with the same sequence. [ath12k MAC start and scan](https://github.com/torvalds/linux/blob/v7.1/drivers/net/wireless/ath/ath12k/mac.c) [ath12k regulatory update](https://github.com/torvalds/linux/blob/v7.1/drivers/net/wireless/ath/ath12k/reg.c)

The read-only RDDM capture contains `cmnos_assert_patched.c:604` in Q6-SFR and the formatted assertion reports line 3356 with VAs `0x1ef28a4` and `0x1ef5730`. Both land in the executable `amss20.bin` ELF segment at VA `0x1ee2000`, at file offsets `0x938a4` and `0x96730` respectively. The captured SRAM interval ends at `0x01868000` and contains neither address. Hexagon disassembly around the first address confirms a code path that compares a helper result to 3 and supplies 3356 on the assert path. The earlier nearby assertion using line 3348 calls the same handler. Neither code region gave a readable failed expression or a symbol for the helper. RX starvation fits the missing setup and management traffic, but the condition behind the comparison remains unidentified. A new capture and advancing RX counters are the checks for that hypothesis.

The ARM64 build and packaging completed. Inf2Cat reported no warnings or errors, and both CMS signatures verified against the NX789J test signer. Local fixtures passed for QCC2072 descriptor offsets, RX pointer polarity, data-buffer return and repost, duplicate and malformed completions, WMI and DP BSS parsing, the HTT scan gate, collector output, MHI, and WLFW. The mode-8 hardware run remains pending.

| Packaged file | SHA-256 |
| --- | --- |
| nxpeach.sys | B21539488E35EAE775B78DDD24DED16FC72ACF7434B43FD11F325C4BCCB8BD26 |
| nxpeach.inf | 0B3CA4C83BF9443A293EFD85CC3B81E2BE4D15E891A87DC5BED353D00A2E7C83 |
| nxpeach.cat | 01879877A487A4061ACB339819D4F617B53A32818EA38F0AA07E1BB36EADCE92 |
