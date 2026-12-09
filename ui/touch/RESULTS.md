# Results from the phone (owner's agent)

## 2026-12-06 02:20 - build of your source OK (38400 bytes), signed, installed via devcon as ROOT\HIDCLASS\0000 (Status OK)

### Step 1 (Mode 1) - ran fine, no crash
```
ProbeVote1      = 0x423C43FF
ProbeS4Cbcr     = 0x88000000   (CLK_OFF=1 -> SE4 core clock OFF)
ProbeS4Cmd      = 0x80000000
ProbeS4Cfg      = 0x00100000
ProbeMahbCbcr   = 0x08000000   ProbeSahbCbcr = 0x08000000   (on)
ProbeCoreCbcr   = 0x08004000   ProbeCore2xCbcr = 0x08004000 (on)
GPIO48/49/50 CFG = 0x1 IO 0 ; GPIO51 CFG = 0x0 IO 0   -> function 0 (plain GPIO, pull-down), NOT muxed to QUP
GPIO161 (reset) CFG = 0x1 IO 0 ; GPIO162 (irq) CFG = 0x1 IO 0  -> inputs w/ pull-down, both low
ProbeSeClocked  = 0
```
Reading: UEFI leaves the whole touch path untouched (no pin mux, SE clock off, reset low). Assume the touch LDOs are OFF
too (L4/L14) until proven otherwise.

### Step 2 (Mode 2) - ran, no crash, chip did not answer
```
Phase            = goodix-init-failed
InitFwRev        = 0x102   InitProtocol = 1 (SPI)   InitSerClk = 0x11   SpiInitStatus = 0
GoodixConfirmOk  = 0       GoodixConfirmRx = 19 00 00 00 ...
GoodixInitStatus = 0xC00000A3 (STATUS_DEVICE_NOT_READY)  LastStatus = same
SpiTxCount = 0  SpiRxCount = 0  SpiErrCount = 3
```
So: SE4 firmware IS loaded (SPI protocol) and the SE inits, but every transfer errors (no TX/RX bytes counted).

### What I need next from you (in this order, each as a new done-N step + TEST.md section)
1. Log WHY transfers fail: M_IRQ_STATUS / S_IRQ_STATUS / GENI_STATUS / M_CMD state + FIFO status after each failed
   transfer (registry counters), and the GPIO 48-51 CFG values AFTER your init (confirm the pinmux function you write;
   check the QUP SE4 function number for gpio48-51 in upstream pinctrl-sm8750.c and cite it).
2. Power: the IC is almost certainly unpowered (reset held low by pull-down, nothing initialised). Add an RPMh VRM vote
   for pm_humu_l4 (1.8 V) and pm_humu_l14 (3.2 V) - find their cmd-db names/addresses (VRM resource names like
   "ldoN4"/"ldoN14" for the right PMIC SID; check upstream sm8750 dts rpmh-regulators + the Android DT around line
   7996/8178 of ..\..\dt\live.dts) and how PLAN.md describes the RPMh writes we already did from Windows (clka1).
   Read-only first: a step that just reads cmd-db and prints the addresses + current votes, before any write.
3. Then the GT9916 power-on sequence like goodix_berlin_core.c (iovdd, avdd, delays, reset high, wait, confirm).
Rules unchanged. Only RPMh votes for those two LDOs, nothing else on the PMIC.

## 2026-12-06 02:46 - steps 5, 6, 7 (driver 43008 bytes), no crashes

### Step 5 (Mode 2): pinmux good now, SPI transfer stalls in YOUR FIFO handling
```
InitGpio48Cfg = 0x87, 49/50/51 = 0x84 (func 1)   InitGpio161Cfg = 0x200 (output)   InitGpio162Cfg = 0x3
SpiFailReason = 1   SpiFailMIrq = 0x40000000 (M_TX_FIFO_WATERMARK)   SpiFailSIrq = 0
SpiFailGeniStat = 0x41 (M_GENI_CMD_ACTIVE)   SpiFailMCmd = 0x08000000   TxFifo/RxFifo status = 0
SpiFailTxIdx = 0  SpiFailRxIdx = 0  SpiFailLen = 13   SpiTx/Rx = 0, Err = 3
```
=> the command is started and the SE raises TX watermark asking for data, but 0 words were ever written to
SE_GENI_TX_FIFOn. Fix the FIFO PIO loop like spi-geni-qcom.c (geni_spi_handle_tx: on M_TX_FIFO_WATERMARK write up to
(fifo_depth - watermark) words, little-endian packed per bytes-per-word, clear the irq via M_IRQ_CLEAR, set
TX_WATERMARK_REG to 0 after the last word; on RX watermark / RX_LAST drain RX FIFO using RX_FIFO_STATUS word count +
last-byte-valid). Also check you program SE_SPI_TRANS_LEN / TX/RX_TRANS_LEN, SPI_TRANS_CFG, M_CMD opcode
(SPI_FULL_DUPLEX = 3 << 27 ... MCmd shows 0x08000000 = opcode 1 = SPI_TX_ONLY? check), and SE_IRQ_EN / M_IRQ_EN.
Polling is fine (no interrupt connected) - just poll M_IRQ_STATUS in the loop.

### Step 6 (Mode 5, read-only): cmd-db works
```
CmdDbLdob4Addr = 0x40800   CmdDbLdob14Addr = 0x41900
RpmhLdob4  Mv 1800 En 0 Mode 7 Stat 0x10101
RpmhLdob14 Mv 3200 En 0 Mode 7 Stat 0x10101       => both touch LDOs were OFF
```

### Step 7 (Mode 6): votes + power-on OK
```
PowerLdob4Mv 1800 En 1   PowerLdob14Mv 3200 En 1   PowerOnStatus 0
GoodixConfirmRx now FF FF FF FF ... (was 19 00 00 00) -> chip powered, MISO idles high; same SPI FIFO stall as step 5
```
Next: fix the FIFO PIO path (new done-8), then the confirm / FW version / IC info read, then step 3 (HID).

## 2026-12-06 03:16 - step 8 (0.3.0.0, 43520 bytes): same stall (fresh values; I now wipe Parameters before each run)
```
Mode 6: PowerLdob4/14 En 1, PowerOnStatus 0, InitTxFifoDepth 16, InitRxFifoDepth 16, SpiInitStatus 0
SpiFailReason 1  SpiFailMIrq 0x0 (!)  SpiFailGeniStat 0x41  SpiFailMCmd 0x08000000  TxFifo 0 RxFifo 0  TxIdx 0 RxIdx 0 Len 13
GoodixConfirmRx 19 00 00 00 ...  SpiTx 0 Rx 0 Err 3
```
Notes:
- M_CMD0 still reads back 0x08000000 (opcode 1) although you now write SPI_FULL_DUPLEX (0x18000000) - log what you write
  vs. read back, and the M_CMD0 write order (Linux: trans cfg/len regs first, then writel(cmd|params, M_CMD0) last).
- **Main suspect: the SE is in GSI-only mode.** Log GENI_IF_DISABLE_RO (0x64) bit 0 = FIFO_IF_DISABLE, plus GENI_CLK_CTRL_RO,
  SE_GENI_DMA_MODE_EN, SE_GSI_EVENT_EN, SE_IRQ_EN, GENI_DMA_MODE_EN (0x258) before/after init. Upstream spi-geni-qcom.c
  spi_geni_init(): `fifo_disable = readl(base + GENI_IF_DISABLE_RO) & FIFO_IF_DISABLE;` -> if set, PIO/FIFO is impossible and
  the SE must use GPI DMA (the Android DT has `dmas = <&gpi_dma1 ...>` for this SE). If FIFO_IF_DISABLE=1: implement the GPI
  path (gpi_dma1 base/channels from ..\..\dt\live.dts, upstream drivers/dma/qcom/gpi.c: GPII channel/event ring setup,
  TRE GO + CONFIG0 + DMA TX/RX TREs, doorbells, poll event ring - polling only, no interrupts), or find out if
  SE_GENI_FIFO_IF_DISABLE can be cleared (normally set by TZ/QUP firmware - do NOT touch QUPv3 common/secure registers).
Please produce done-9 with these diagnostics first (read-only addition, cheap to run), then the fix.

## 2026-12-06 03:46 - step 9 (0.4.0.0, 45568 bytes), Mode 6: **FIFO_IF_DISABLE = 1 confirmed -> SE4 is GSI-only**
```
Pre/Post/SpiFail IfDisableRo 1 (FIFO_IF_DISABLE)  ClkCtrlRo 1  DmaModeEn 0  GsiEventEn 0  IrqEn 0xF
PreGeniStat 0x41 (CMD_ACTIVE already BEFORE our init, unchanged by FORCE_DEFAULT)  PreMCmd0 0x08000000  Ios 5
PreMIrqEn 0x4C00003B  MIrqStat 0
SpiFailMCmd (what the driver passed) 0x08000000 = readback -> your transfer passes opcode 1 itself, check the caller
GoodixConfirmTxStatus 0x80000011  RxStatus 0xFFFFFFFF  Rx all 0  SpiTx/Rx 0 Err 3   (chip powered, LDO votes OK)
```
=> PIO/FIFO can never work on this SE. Please do done-10: polling GPI DMA path (gpi_dma1 from ..\..\dt\live.dts:
base, size, which GPII/EE + channel ids the `dmas = <&gpi_dma1 ...>` of the touch SPI node uses; upstream
drivers/dma/qcom/gpi.c + spi-geni-qcom.c GSI path: GPII ALLOCATE/START channel + event ring via GPII CNTXT regs,
CONFIG0 TRE, GO TRE, DMA TX/RX TREs, doorbells, poll event ring). Use contiguous non-cached memory
(MmAllocateContiguousMemorySpecifyCache) for rings/buffers. Log every GPII state/err register to Parameters and
flush a breadcrumb before the first GPI register write. Never touch QUPv3 common/secure regs or other GPIIs.
Also set SE_GSI_EVENT_EN / SE_IRQ_EN / DMA mode bits like geni_se_select_mode(GENI_GPI_DMA).

## 2026-12-06 04:20 - step 10 (0.5.0.0, 50688 bytes), Mode 6: GPI init OK, then the phone HARD-RESET (no bugcheck/dump)
```
GpiScan Ev/Ch0/Ch1 states 0, GpiGpiiId 1, GpiDmaPa 0xFA9E5000 (32-bit), GpiInitOk 1, GpiErrorLog 0
GpiEvCntxt0 0x10110012  GpiCh0Cntxt0 0x1020001A  GpiCh1Cntxt0 0x10200112   PostDmaModeEn 1, SpiInitStatus 0, PowerOnStatus 0
then nothing more was flushed: the first GpiDmaSpiTransfer (confirm read) froze the SoC -> watchdog/TZ reset, back in ~2 min
```
Main suspect: **SMMU.** gpi_dma1 in live.dts: `iommus = <&apps_smmu 0xb6 0x0>`, `dma-coherent`, and qup1_se_iommu_region
`iommu-addresses = <0x274 0x0 0x40000000 0x274 0x50000000 0xb0000000>` (i.e. under Android GPI uses IOVAs only above
0x40000000 / reserved holes). Under Windows nothing programs apps_smmu for SID 0xB6, so the GPI's first ring/TRE fetch
(phys 0xFA9E5000) goes through whatever UEFI left in the SMR/S2CR for 0xB6 (fault/unmapped CB -> global fault -> reset).
done-11 please:
1. Read-only first (Mode 7?): find apps_smmu base in live.dts (`apps-smmu@15000000`?), scan SMMU_SMRn / S2CRn
   (ARM SMMUv2: GR0 + 0x800 + 4n SMR, + 0xC00 + 4n S2CR, sCR0 at GR0+0, IDR0/1 for counts) and log which SMR matches
   SID 0xB6 (mask!), its S2CR TYPE (0 = translate to CBNDX, 1 = bypass, 2 = fault), CBNDX and that CB's SCTLR/TTBR0/
   FSR. Also sCR0 (CLIENTPD / USFCFG). Log GPI register snapshot RIGHT BEFORE ringing the first doorbell, flush, and
   flush again after each poll milestone so the next crash leaves a trail.
2. Also before any doorbell: TRE/ring dumps (first 4 TREs as hex) into Parameters, flushed.
Do NOT write SMMU registers in done-11 (read-only); we decide the fix from the readings (bypass S2CR for that one
stream, or an identity CB, or using memory UEFI already maps).

## 2026-12-06 04:47 - step 11 (0.6.0.0), Mode 7 read-only SMMU probe: ran fine, no crash
```
SmmuScr0 0x00240406 (CLIENTPD 0, GFRE 1, GFIE 1, USFCFG 1 = unmatched streams FAULT)   Idr0 0x4C01C384  Idr1 0x60000053
Gfsr/Gfar/Gfsynr 0 (after the reboot)   NumSmrg 128  NumCb 83  PgSz 4K  CbBaseOff 0x80000
ValidSmrCount 5 (idx 0..4)  FreeSmrIdx 5   SID 0xB6: NO match   SID 0xA3: NO match
```
=> confirmed: GPI SID 0xB6 is an unmatched stream with USFCFG=1 -> global fault -> what froze/reset the phone in step 10.
done-12 please:
1. Also log the 5 valid SMR/S2CR pairs (idx 0..4, raw values) so we copy whatever UEFI uses (likely bypass S2CR
   for display/PCIe/UFS).
2. New Mode 8 = Mode 6 + before GpiDmaInit: if no SMR matches 0xB6, claim the first free SMR index (5, re-check it
   is still invalid right before writing): write S2CR(n) = bypass (TYPE=1 in bits[17:16], other fields like the UEFI
   bypass entries from (1), e.g. same SHCFG/MTCFG/MemAttr), then SMR(n) = VALID(bit31) | mask 0 | ID 0xB6 (S2CR first,
   SMR last, read back both, flush breadcrumb before each write). Only that one index, no other SMMU writes; never
   touch sCR0 or any CB. On unload leave it (harmless) or invalidate it - your call, log it.
   Note SMR ID/MASK field widths from Idr0 (EXIDS? NUMSIDB = bits[12:9]) - check the SMR format (Idr0 bit 8 EXIDS ->
   if extended IDs are in use, the valid bit is S2CR.EXIDVALID instead of SMR bit31).
3. Then the GPI transfer as in step 10, with the breadcrumbs from step 11.

## 2026-12-06 05:25 - step 12 (0.7.0.0), Mode 8: claim "worked" but the S2CR was turned into FAULT -> same hard reset after doorbell
```
UEFI valid entries (ExidEnable 0):  idx0 SMR 0x80000060 S2CR 0x0 | idx1 0x80000040 / 0x1 | idx2 0x80020800 / 0x2
                                    idx3 0x80000480 / 0x3 | idx4 0x80011000 / 0x0
   -> all UEFI entries are TYPE 0 (translate) with CBNDX 0..3; there is NO bypass entry to copy.
SmmuClaimIdx 5  S2crWr 0x00010000 (bypass)  **S2crRd 0x00020000 (TYPE 2 = FAULT)**  SmrWr = SmrRd 0x800000B6
GPI init OK again (GPII 1), PreTx TREs dumped, PreSeGeniStat 0, then reset right after the doorbells (~3 min back).
```
=> the S2CR write is trapped/filtered (hypervisor/TZ SMMU virtualisation, as on Qualcomm with Gunyah): **bypass is
forbidden**, it gets rewritten to fault. So the stream must TRANSLATE through a context bank.
done-13 please (read-only first, Mode 9):
1. Log GR1 CBAR(n) (GR1 = GR0 + page size, CBAR at +4n, CBA2R at +0x800+4n) and, for CB 0..3 (the ones UEFI uses) +
   a few unused ones, SCTLR (M bit!), TCR/TCR2, TTBR0 lo/hi, MAIR0, CBAR type/VMID, FSR, FAR.
2. If some UEFI CB has SCTLR.M = 0 (S1 translation off) or its TTBR0 points at an identity table that covers DDR, the
   fix is S2CR TYPE 0, CBNDX = that CB for SID 0xB6 (and the readback tells us if that is allowed). Walk that CB's
   page table read-only (map TTBR0 phys) for our DMA PA (we got 0xFA9E5000/0xFA9E6000) and log whether it is mapped
   and to what.
3. If not: plan B is a new CB with our own identity S1 table for our 16 KB DMA block (needs CBAR/CB writes - describe it,
   but don't write CB registers yet; we'll see first what the hypervisor lets through, CBs may also be filtered).
Also: the slot-5 claim stays active until reboot (harmless since it faults like before); Mode 8 should now refuse to
ring doorbells if S2crRd TYPE != the type written.

## 2026-12-06 05:50 - step 13 (0.8.0.0), Mode 9 read-only CB probe: ran fine
```
CB0..3 CBAR 0x0001F000 (TYPE 1 = S1 translate / S2 bypass)  CBA2R 1 (VA64)  TTBR0 0  MAIR0 0  TCR 0  TCR2 0x60  FSR 0x400
  SCTLR: CB1/2/3 = 0xE0 (M=0 -> S1 translation DISABLED), CB0 = 0x0A9F00E0 (M=0 too, odd upper bits)
CB4 CBAR 0x000100FF SCTLR 0xE0 (also M=0)     CB5..7: CBAR 0, other regs random (unallocated)
FAR values look random (not meaningful)
```
=> UEFI's CBs are "S1 off + S2 bypass" = effectively identity. That is what the HLOS-visible SMMU allows instead of
S2CR bypass. **done-14:** Mode 8 again, but the claimed S2CR(5) = TYPE 0 (translate) with CBNDX = 1 (exactly like
UEFI's idx1 entry: S2CR 0x00000001), SMR(5) = 0x800000B6. Keep the readback guard (abort before any doorbell if
S2crRd != 0x1). Don't touch CB registers. Then the GPI transfer + Goodix confirm/FW version/IC info as planned.

## 2026-12-06 06:25 - step 14 (0.9.0.0), Mode 8: SMMU claim ACCEPTED, but the phone still hard-reset after the doorbells
```
SmmuClaimIdx 5  S2crWr = S2crRd = 0x00000001 (CB1)  SmrWr = SmrRd = 0x800000B6  ClaimStatus 0   <- the hypervisor took it
GpiInitOk 1 (GPII 1)  PreSeDmaMode 1  PreSeGsiEventEn 0xF  PreSeGeniStat 0  Ev/Ch RPs set, PowerOn 0, Ldob4/14 on
then hard reset (no bugcheck, back via USB after ~4 min)
```
**Your breadcrumbs are lost:** NtFlushBreadcrumb writes `Phase`, and at boot the driver overwrites Phase with "disarmed".
done-15 please:
1. Breadcrumbs into a separate value `Crumb` (string) plus `CrumbSeq` (DWORD, ++ each), never cleared by the driver
   (the tester wipes Parameters before each run anyway). Flush after each.
2. Split the first transfer into separately armed sub-steps via a new DWORD `GpiStop` (0 = full):
   1 = stop after GPII init (no CONFIG0/GO TRE, no doorbell) and dump GPII ch/ev CNTXT + GPII error/status regs
       (GPII_n_ERROR_LOG, CNTXT_GLOB_IRQ_STTS, CNTXT_GPII_IRQ_STTS, CH/EV IRQ STTS)
   2 = ring ONLY the RX doorbell (CH1, the IN channel, its TREs point at our RX buffer), poll 50 ms, dump + stop
   3 = ring TX doorbell too, poll 50 ms, dump + stop (= today's crash point if 2 survives)
   Dump the full TX TREs (4 dwords each, hex) and RX TRE too - the registry showed GpiPreTxTre* as REG_BINARY.
3. Double-check from upstream gpi.c the doorbell offsets (GPII_n_CH_k_DOORBELL_0 = 0x22000 + 0x1000*n + 8*k,
   EV doorbell 0x22100 + ...) relative to the EE base (0xA00000 + ee-offset 0x10000) and that ring base/RP/WP are
   physical (we use S1-off CB1, so IOVA == PA). If anything lands on a non-GPII page, that is the reset.

## 2026-12-06 07:00 - step 15 (0.10.0.0), Mode 8: crumbs work; GpiStop 1 OK, 2 OK, 3 = hard reset AT the TX doorbell
```
GpiStop 1: Ev 0x10110012 (allocated), Ch0 0x1020001A / Ch1 0x10200112 (STARTED), ErrorLog/TypeIrq/Glob/Gpii/SrcCh/SrcEv 0
GpiStop 2: RX doorbell rung, survived; Ch1 RP unchanged, no events, no errors. RX TRE: FA9E3000 00000000 0000000D 00100000
           (no IEOT flag on the RX DMA TRE - upstream sets IEOT on the RX TRE, the RX completion event comes from it)
GpiStop 3: last Crumb "gpi-pre-db" (seq 14) -> reset on/right after the TX doorbell write (isDuplex = 0, so no RX DB).
  TX TREs: CONFIG0 03000004 00000000 00000004 00220001 | GO 00000001 00000000 00000000 00200001 | DMA FA9E2000 0 0000000D 00100200
```
Notes / asks for done-16:
1. GO cmd = 1 (TX only) for the Goodix confirm READ. goodix_berlin_spi does a single full-duplex transfer
   (tx header + dummy, rx data) -> use SPI_DUPLEX (3), GO dword2 = rx_len, RX TRE with IEOT, RX DB before TX DB.
2. The first time GPI fetches from DDR (TX doorbell) the SoC dies. SPI4's own DT node (live.dts ~24232) has
   `interconnect-names = "qup-core","qup-config","qup-memory"` with `qup-memory = <&aggre? 0x6 &mc_virt? 0x201>` -
   under Windows NOBODY votes that NoC path (UEFI only votes what it uses). A master on an un-voted / clock-gated NoC
   path = bus hang = watchdog/TZ reset, exactly what we see. Resolve the phandles 0x276/0x7f/0x80/0x7e/0x46 in live.dts,
   map them to upstream sm8750 interconnect (drivers/interconnect/qcom/sm8750.c: which BCMs - e.g. QUP1, SH0/MC0/ACV,
   CN0, any aggre1/SNoC BCM - those nodes use) and:
   a) read-only first: cmd-db lookup of those BCM names (addresses), log them (Mode 10);
   b) then Mode 8 with RPMh BCM active+sleep... (active-only is enough for the test) votes for those BCMs (vote = a
      non-zero AB/IB like Linux "qup-memory" min, e.g. VALID|vote_x/y small), same TCS mechanism as your LDO votes.
   Only BCM votes for that path + the two LDOs; nothing else.
3. Also do a test without any NoC vote but with the S2CR(5) claim pointing at CB 0 instead of 1? - no, skip; the NoC
   theory first.

## 2026-12-06 07:30 - step 16 (0.11.0.0): Mode 10 OK, Mode 8 with BCM votes still hard-resets at the TX doorbell
```
Mode 10: cmd-db BCM addrs QUP1 0x50044 CN1 0x50034 SN2 0x50018 SN0 0x50010 SH0 0x50004 MC0 0x50000 CN0 0x50030
         SH1 0x50008 ACV 0x50068 (9/9 found)
Mode 8:  BcmVoteCount 9, FailMask 0, Status 0  -> votes accepted;  last Crumb "gpi-rx-db-rung" (seq 19), then reset
         TREs now duplex: GO 00000003 00000000 0000000D 00200801, RX DMA ...00100200 (IEOT) - look right
```
=> NoC vote was not (or not the only) cause. New findings in live.dts (please read them):
- `qup1_gpi_iommu_region` (phandle 0x273, = gpi_dma1 `memory-region`): `iommu-addresses = <&gpi 0x0 0x100000 &gpi
  0x200000 0xffe00000>` -> under Android the GPI only ever uses IOVAs 0x100000..0x1FFFFF.
- the QUP1 SE wrapper `qcom,qupv3_1_geni_se@ac0000` has its OWN stream: `iommus = <&apps_smmu 0xa3 0x0>`,
  `qcom,iommu-geometry = <0x40000000 0x10000000>`, `qcom,iommu-dma = "fastmap"`, + qup1_se_iommu_region.
Theory: ring/TRE fetches go out as SID 0xB6 (survived: RX DB in stage 2 + the RX DB here), but the DATA of the
first TX DMA TRE (our TX buffer) is read by the SE/QUP wrapper master = SID **0xA3**, which is unmatched -> USFCFG
fault -> reset. done-17 please: claim a 2nd free SMR for SID 0xA3 -> S2CR 0x1 (CB1), same guard/readback, then
the same Mode 8 transfer. If that still dies, plan B = a translating context bank of our own (free CB >= 5,
S1 4K tables mapping IOVA 0x100000.. (and 0x40000000.. for 0xA3) -> our PA); describe it but don't build it yet.

## 2026-12-06 07:50 - step 17 (0.12.0.0), Mode 8: **SPI WORKS - GT9916 answers, no crash** (SID 0xA3 was the culprit)
```
SmmuClaim 0xB6 -> idx5, 0xA3 -> idx6, both S2CR 0x1 (CB1) read back OK, ClaimStatus 0
GpiFirstEv FA9E0800 00000000 0200000D 01220003   SpiTx 3 Rx 2 Err 0
GoodixConfirmOk 1, ConfirmRx AA AA AA AA AA AA AA AA
GoodixFwVer (26 bytes): 42 45 52 4C 49 4E | 02 00 04 | 00 | 39 39 31 36 00 00 00 00 | 07 00 02 25 | 00 | FF | 00 00
   = rom_pid "BERLIN", rom_vid 02 00 04, patch_pid "9916", patch_vid 07 00 02 25, sensor_id 0xFF
GoodixFwCsumOk 0  -> GoodixInitStatus 0xC000009C
```
FwCsum fails because you read 26 bytes: upstream `struct goodix_berlin_fw_version` is 28 bytes (… reserved[2] +
`__le16 checksum`), checksum = 16-bit sum of the first 26 bytes (goodix_berlin_checksum_valid). Fix the length, then
read IC info (goodix_berlin_get_ic_info, variable length + checksum) and go on with **step 3: HID via VHF** (Mode 3).
Keep the BCM votes + both SMR claims in the Mode 3/4 path. Note for later: the claims/votes don't survive a reboot
(UEFI resets the SMMU), so the driver must redo them on every start - already the case in Mode 3/4 I think.

## 2026-12-06 08:20 - step 18 (0.13.0.0): FW + IC info OK; Mode 3 (Arm 1 one-shot) runs, Windows has a touch screen
```
Mode 8: FwVer 28 B csum OK (... C8 03), IcInfoLen 244 csum OK, DrvSen 0x2812, MiscOff 55, CmdAddr 0x10174,
        FrameAddr 0x10400, TouchAddr 0x10308, InitStatus 0, Spi Tx 5 Rx 4 Err 0
Mode 3: Phase touch-running, VhfCreateStatus 0. PnP: "NX789J Goodix GT9916 Touchscreen" OK, VHF HID device OK,
        "HID-compliant touch screen" (HID\HID_DEVICE_SYSTEM_VHF\...) OK
        Idle (nobody touching): TouchIrqCount ~15/s (194 -> 346 -> 481 -> 602 over 30 s), TouchEventCount 0,
        TouchErrCount 0, VhfReportCount 0
```
I ran Mode 3 with Arm 1 (one-shot), not Arm 2: a persistent arm that crashes would boot-loop. Physical touch test still
pending (needs the owner at the phone). Asks for done-19:
1. Log what the idle IRQs are: last event header hex (first 8 bytes at TouchAddr), counts per event type
   (touch / request / other / empty), IRQ pin level at each poll, so we can tell "level-low counted as IRQ"
   from "IC really sends frames". If it is a level/polling artefact, count edges only. Also check the Berlin protocol
   needs the event-ack write (upstream goodix_berlin_irq: after reading, write 0 to the touch-data header / clear sync).
2. A `TouchLog` ring: last 8 decoded contacts (id, x, y, tip) as REG_BINARY, flushed max once per second, so the
   tester can verify a real touch without screen access.
3. Arm 2 safety: count boots with Arm 2 where the driver did not reach "touch-running" + a clean flush; after 2
   failed boots auto-disarm (Arm 0). Only then is Arm 2 safe to use.

## 2026-12-06 08:46 - step 19 (0.14.0.0), Mode 3 Arm 1: runs, idle diagnostics
```
Phase touch-running, VhfCreateStatus 0. Idle 20 s (nobody touching):
irq(low polls) 59 -> 201 -> 360 (~15/s), IrqEdgeCount 12 -> 43 -> 74 (~3 falling edges/s), IrqPinLevel 1 at sample time
EvTypeEmpty = all of them, Touch/Request/Other 0, TouchEventCount 0, VhfReportCount 0, LastPollHdrHex 00 x8
(0.13 had also counted 23.6k idle IRQs over 30 min with 0 events -> no touches happened in that time either)
```
Reading: the IC pulses INT ~3x/s while idle with an empty event header (probably its idle/heartbeat scan); each low
pulse is seen by ~5 polls. Harmless, but count/handle only falling edges (or level-low once per pulse) to save SPI
traffic and battery. Physical touch still untested (owner not at the phone yet). Arm 2 guard not tested yet (I keep
using Arm 1 until a real touch is verified).
Next: please go on with step 4 (BRIEF: IRQ-driven via TLMM summary IRQ / GSIV if possible instead of polling, and
suspend/resume with the display / Modern Standby), keeping polling as the fallback. Also the edge-only change above.

## 2026-12-06 09:16 - step 20 (0.15.0.0), Mode 4 Arm 1 on root\nxtouch: runs, edge-only + fallback OK
```
HwIrqConnected 0, IrqFallbackPolling 1, HwIsrCount 0, D0Entry 1 / D0Exit 1, DisplayOnCount 1, DisplayOffCount 0
irq == edge now (19 -> 49 -> 80 in 20 s, ~3/s idle), low polls 374, all EvTypeEmpty, VhfReportCount 0
```
Edge-only works (SPI polls cut ~5x). Display-off/on path untested (can't toggle the console display from SSH;
needs the owner). Still no physical touch test - owner away.
DSDT/HW IRQ (GSIV 0xF0 shared level TLMM summary): NOT installed yet. Concern: the summary IRQ is shared by every TLMM
GPIO whose INTR_CFG has the enable bit + APSS target; your ISR only clears GPIO162, so any other UEFI-enabled GPIO
interrupt would be a level-IRQ storm (hang). Before I install it, please add to Mode 5-ish read-only probe: scan all
TLMM tiles (0..N gpios, INTR_CFG bit0 enable + target bits, INTR_STATUS) and log which GPIOs are enabled/pending, and
make the ISR return FALSE (not ours) unless GPIO162 status is set. Then also: review the HID path once more
(axes scaling 0x4C00 x 0xA800 -> logical max in the report descriptor, X/Y orientation vs the 1216x2688 portrait
panel, contact count max, scan time) so the first real touch works first time. done-21 when ready.

## 2026-12-06 09:47 - step 21 (0.16.0.0), Mode 11 read-only TLMM scan: clean
```
TlmmIrqEnabledCount 0, PendingCount 0, ApssEnabledCount 0  -> NO GPIO interrupt enabled anywhere (no storm risk)
TlmmGpio162IntrCfg 0x742 (enable bit 0 = 0), IntrStat 0
```
GSIV confirmed: DT tlmm `interrupts = <0 0xd0 4>` = SPI 208 -> GSIV 0xF0; live DSDT \_SB.GIO0 (0x0F100000) already lists
0xF0 Level/ActiveHigh/Shared. Side note: DT `tlmm-vm-gpio-list` reserves exactly GPIO 48-51, 161, 162 (+ others) for the
Android trusted-UI VM - explains the GSI-only SE / TUI setup; irrelevant under Windows.
Owner side (me) does the ACPI part now: \_SB.NXTS (_HID NXTS0001) with ONLY the Interrupt resource (no Memory32Fixed -
your driver maps by constant PA, and overlapping GIO0/GCC ranges would cause a resource conflict), INF gets ACPI\NXTS0001,
the root\nxtouch instance is removed. Will report Mode 4 HwIrqConnected/HwIsrCount. No new step needed from you until then.

## 2026-12-06 10:10 - ACPI wiring done by me: touch now starts at boot from ACPI\NXTS0001 (Mode 4), but the ISR never fires
- live/dsdt_touch.dsl/.aml = dsdt_urspld + `\_SB.NXTS` (_HID NXTS0001, only `Interrupt(Level, ActiveHigh, Shared) {0xF0}`),
  loaded with asl /loadtable; root\nxtouch removed; Parameters Mode 4 Arm 1 -> rebooted.
- After boot: ACPI\NXTS0001\0 "NX789J Goodix GT9916 Touchscreen" OK, HID-compliant touch screen OK, Phase touch-running,
  GoodixInit 0, Vhf 0, HwIrqConnected 1, HwIrqVector 2560, IrqModeActive 1, IrqFallbackPolling 0, no storm (interrupt time 0.2 %).
- ~5 min idle: HwIsrCount 0, HwIsrNotOursCount 0 (ISR never called at all), but TouchIrqCount 21 / IrqEdgeCount 21 / EvTypeEmpty 21
  (your wait-with-timeout poll still sees the pulses), IrqLowPolls 37.
=> the GIC never sees GSIV 0xF0 from GPIO 162. done-22 please:
1. Log TLMM_INTR_CFG(162) right after your enable (readback) + INTR_STATUS while the pin is low; cite the SM8750 bit layout from
   upstream pinctrl-sm8750.c / pinctrl-msm.h (intr_enable_bit, intr_status_bit, intr_target_bit + intr_target_kpss_val,
   intr_raw_status_bit, intr_polarity/detection bits, and the newer intr_wakeup_enable_bit / intr_wakeup_present_bit). 0x742 is the
   pre-enable value - check whether a wakeup/PDC-routing bit is set that diverts GPIO162 to the PDC instead of the summary IRQ
   (DT tlmm has wakeup-parent = pdc; mpm/pdc map for gpio162), and clear it for the summary path if so.
2. Also test detection = edge (falling) vs level-low and polarity; the summary line is level/high to the GIC.
Keep everything else; polling fallback must stay.

## 2026-12-06 10:20 - step 22 (0.17.0.0): HW IRQ WORKS (cfg 0x35B), but it BUGCHECKED 0xA after ~25 s -> fixed by me in 0.17.0.1
- 0.17.0.0 on ACPI\NXTS0001 Mode 4 IrqTrigger 0: Tlmm162IntrCfgPost 0x35B, HwIsrCount 99 / NotOurs 0, then BUGCHECK 0xA
  (0x20, IRQL 2, read, PC ntoskrnl+0x27e42c), minidump 120626-7984-01.dmp, rebooted by itself.
- Cause: `NxtouchIsr` called **KeSetEvent at DIRQL** (only legal <= DISPATCH_LEVEL -> dispatcher corruption).
  Fix (mine, 0.17.0.1, nxtouch.c): ISR does `WdfInterruptQueueDpcForIsr(Interrupt)`, new `NxtouchIsrDpc` does the KeSetEvent;
  `WDF_INTERRUPT_CONFIG_INIT(&irqCfg, NxtouchIsr, NxtouchIsrDpc)`. Please keep this in your source (it is in nxtouch.c now).
- 0.17.0.1 soak 90 s: no crash, HwIsrCount 7599 -> 25699 (**~240 ISR/s**), NotOurs 0, all EvTypeEmpty, CPU 2 %, intr time 0.2 %.
  Polling saw only ~3 falling edges/s -> with the HW IRQ the INT pin is retriggering ~80x more often. Suspects: our own
  event-ack write (write 0 to TouchAddr) or the empty-header read makes the IC pulse INT again; or the status clear is wrong
  (raw-status bit 4 / write 0 to INTR_STATUS). done-23: find the source (log per-ISR pin level + a 1 s histogram, try
  IrqTrigger=1 level-low, try skipping the ack for empty headers like upstream goodix_berlin_irq - upstream only acks when
  the event header is non-empty?), aim for <= the polling edge rate.

## 2026-12-06 10:45 - FIRST PHYSICAL TOUCH TEST (owner at the phone): nothing happens
- 0.17.0.1 Mode 4 (HW IRQ) running 22 min: HwIsrCount 287433, EvTypeEmpty 287400, EvTypeTouch/Request/Other 0, TouchEventCount 0,
  VhfReportCount 0, TouchLog empty, LastPollHdrHex 00 x8 - owner tapped/dragged repeatedly: still 0 touch events.
- The ~240 INT/s are constant with or without a finger -> that is a **240 Hz frame rate**: the IC runs Android's THP firmware and
  streams RAW frames (FrameDataAddr 0x10400), never coordinate events at TouchDataAddr 0x10308. (Polling at ~15 Hz only caught ~3
  edges/s because the pulses are short.) This is the "does the firmware support coordinate mode" question from BRIEF.md.
done-24 please (diagnostic first, read-only to the IC except documented runtime commands; NO firmware/flash writes):
1. Mode 12: on each INT read the frame header + first ~64 bytes at FrameDataAddr (0x10400) (and the 8-byte header at 0x10308),
   keep min/max/changing-byte stats per second into Parameters, so we can see frames change when the owner touches.
2. Find how to put this firmware into coordinate-report mode: upstream goodix_berlin (GOODIX_BERLIN_CMD... ), the Goodix
   Berlin/THP Android driver (goodix_thp / goodix_brl in Android vendor modules - check ..\..\dt and any extracted vendor .ko
   strings in the repo), look for commands like "switch to coordinate/normal mode", "frame/THP mode off", "gesture/report
   type" written to CmdAddr 0x10174 (Berlin cmd packet: [state, 0, len, cmd, data..., checksum]). Try only documented runtime
   commands (e.g. the ones goodix_berlin_core sends at init/resume), log the reply/state, and whether events at 0x10308 appear.
3. If coordinate mode really does not exist in this firmware, say so - plan B is host-side processing of raw frames (diff vs
   a baseline frame, find peaks, centroid) which we would then build.

## 2026-12-06 10:47 - step 23 (0.18.0.0), Mode 4 IrqTrigger 0 IrqSkipSpi 1: INT is autonomous, exactly 240 Hz
`IsrRateHistStr 240 240 240 240 240 240 240 240`, HwIsrCount 9113 in ~38 s, IsrPinLow 9112 / High 1, IsrStatAfterClrNonZero 0.
=> with ZERO SPI traffic the IC still pulses INT at exactly 240/s: not a retrigger from our reads/acks, it is the THP raw-frame
rate (see 10:45 entry). Nothing to fix in the IRQ path. Priority is now done-24 (frame mode -> coordinate mode, or plan B).
Left running with IrqSkipSpi 1 (no SPI load) until done-24.

## 2026-12-06 11:05 - step 24 (0.19.0.0) Mode 12 with the owner touching: no coordinate mode -> go PLAN B
- Pass 1 (FrameCmdTest 0): FrameRateSec 240, ReadErr 0, header `80 02 07 02 <u16 frame counter> C6 07 00 00 01 00 ..`, data ~0x4F00.
  Layout: FrameHeadLen 16, MutualStructLen 1454, SelfStructLen 132, TouchHeadLen 8, PointStructLen 8, MutualRawAddr 0x111D0,
  MutualDiffAddr 0x11D18, IcMiscRaw logged. Owner held + dragged a finger mid-screen: FramePeakChangedBytes stayed 57 / stats
  unchanged - EXPECTED, you only read the first 64 bytes (~first 24 nodes, an edge strip), so this pass says nothing yet.
- Pass 2: FrameCmdTest 1 (90 00) reply 00 80 00 90 00 95 | 2 (00) reply 00 80 00 00 04 00 | 3 (90 01) reply 00 80 00 90 01 96 ->
  all ACKed 0x80, but frames keep streaming at 240 Hz and TouchDataAddr 0x10308 stays 00 x8. With cmd 3 active the owner
  tapped/dragged ~10 s: FrameTouchNonZeroCount 0. => no runtime coordinate mode found; treat the firmware as THP-only.
done-25 = PLAN B, please:
1. Read the whole mutual block every frame (or every 2nd frame = 120 Hz if bus time is tight): from FrameDataAddr (header 16 +
   mutual 1454 + self 132 = 1602 bytes) via one GPI DMA read; log the 18x40 (or whatever drv/sen from IC info) node layout you
   decode + where the s16 grid starts. Prefer the DIFF data if the frame carries diff (values near 0 untouched) - check whether
   frame payload = raw (~0x4F00) or diff; MutualDiffAddr 0x11D18 may be readable directly.
2. Baseline: average the first N frames with no touch (raw), track slow drift (IIR on nodes below threshold).
3. Touch detection: diff = raw - baseline (sign as the data shows), threshold + local-maximum search, up to 10 contacts,
   3x3 weighted centroid -> sub-node position -> scale to 0..1215 / 0..2687 (check axis orientation/flip from the node grid:
   drv x sen vs panel width x height), simple ID tracking (nearest neighbour between frames), tip on/off with hysteresis,
   light smoothing. Report via the existing VHF path (Mode 4 + new switch FrameTouch=1).
4. Debug for the headless tester: per second max |diff| + its node (row, col), contact count, last 8 contacts in TouchLog;
   one "FrameDumpOnce" switch that writes one full decoded diff grid as REG_BINARY.
The owner can test with a finger right away when it lands.

## 2026-12-06 11:12 - step 25 (0.20.0.0) Mode 4 FrameTouch 1 Arm 1, NOBODY touching: 9 GHOST contacts -> disabled (FrameTouch 0, Arm 0)
- Device OK, ReadErr 0, FrameProcRateSec 115, FrameLayoutFmt 0 (legacy flat), FrameReadLen 1632, FrameGridOff 186, IsDiff 0,
  InitHead `80 02 07 02 02 00 C6 07 00 00 01 00 5B 01 00 00`. MutualDiffAddr 0x11D18 probe = all 00 (MaxAbs 0) -> that address is dead in THP mode.
- FrameBaseReady 1 but FrameBaseMin 0 / FrameBaseMax 23127 -> the grid window includes non-mutual data. FrameAutoSign 0xFFFFFFFF,
  FrameMaxAbsDiffSec 1212, peak node row 13 col 3, ActiveContacts 9, TouchEventCount/VhfReportCount 3268 => ghost taps were sent to Windows.
  DrvNum/SenNum registry values are EMPTY (not written).
- Dumps (untouched, one frame) copied to ui\touch\dumps\s25_raw.bin / s25_diff.bin (720 x s16, as 18x40):
  * nodes 0..~621 are ~19500..20480 (0x4C..0x4F high byte); from node ~622 on the data changes: ~5500 x9, 2047, 21800 x16,
    3940 x13, 0, 1, 23122 x9 -> these are self-cap / other blocks, so the mutual grid is NOT 18x40 at offset 186, or it starts earlier.
    IC info DrvNum*SenNum must be checked (not stored!).
  * Temporal noise is huge: diff vs the 32-frame baseline is -853..+968 on an untouched panel, typical +-100..200. Real mutual raw
    should be stable to ~+-20. A per-node offset of ~ -800 occurs on a sparse irregular set of nodes (low-value nodes ~19530 move around).
  So either (a) the frame read is torn / not synced (chip rewriting the buffer during our DMA; header frame counter not checked),
  (b) the payload is not plain s16 raw (multi-frequency interleave, or packed/encoded), or (c) wrong offset/stride.
done-26, please:
1. SAFETY FIRST: add FrameTouchReport (default 0) = compute contacts but do NOT send VHF reports; only 1 sends. Plus cap: if
   >5 contacts appear without a 1 s quiet baseline, rebaseline instead of reporting.
2. Write DrvNum/SenNum and the whole raw IC info (244 B) to the registry; derive grid size/offset from them.
3. FrameDumpOnce -> dump the WHOLE 1632-byte frame (not just the grid) for 8 CONSECUTIVE frames (FrameDumpN = 8, REG_BINARY
   FrameDump0..7), with the header u16 counter of each, read both at the start and (re-read 16 B) at the end of the DMA to detect
   torn reads. Then I can work out the layout and noise offline.
4. Look up the Goodix Berlin THP frame layout (goodix_brl / "berlin" Linux driver: get_frame / raw data, ts_test, or the
   THP daemon format) and try reading the frame right after INT (decim 1, no lag) to rule out tearing.

## 2026-12-06 11:20 - step 26 (0.21.0.0) Mode 4 FrameTouch 1 (Report 0), untouched: safe, 0 VHF reports. 8-frame dump analysed
- OK: DrvNum 18, SenNum 40, ProcRate 241 (decim 1), ReadErr 0, TornCount 0, counters 1965..196C consecutive. ActiveContacts 0,
  TouchEvent/Vhf 0, but FrameGhostRebaseCount 218 / QuietBaselineOk 0 / BaseReady 0 -> it never settles (noise below).
- ReadLen still 1632, FrameGridOff still 186 (the Le16u(buf+6) fix didn't change the result: buf[6..7] = C6 07 = 1990).
- Files: ui\touch\dumps\s26_frame0..7.bin (1632 B each, consecutive frames, untouched), s26_icinfo.bin (244 B).
- MY OFFLINE ANALYSIS of the 8 frames:
  * Header 16 B `80 02 07 02 <ctr16> C6 07 00 00 01 00 D7 01 00 00`, then u16 0x01F9 (505), u16 0x0012 (18), then the ~0x4F00
    mutual data STARTS AT BYTE 20 (not 186!). It runs to byte 1427; from byte 1428 there are 16 values ~5400-5700, then 2449, 2047,
    2, then ~21900 x.., ~7188 block at 1536.., ~23124 at 1600.. So the mutual block is 20..1427 = 1408 B = 704 s16, hmm, not 720 -
    please work out the real layout (maybe 505 = a length/flags field, 18 = drv; maybe the 720-node grid starts at byte 16 and the
    first 2 "nodes" are a sub-header; or rows are 40 wide but 17.6 rows -> check with a finger touch dump later).
  * Odd-byte alignment is garbage; even alignment from byte 20 is correct.
  * NOISE IS BIMODAL, NOT GAUSSIAN: median per-node temporal std ~35 counts (fine), but ~7% of node-samples sit at a second
    level ~860..1200 counts LOWER, randomly per frame, e.g. node (0,2) = 18851 18819 18877 20040 18866 18854 20040 18871 and
    (3,3) = 19539 20394 20386 19525 20407 19549 19546 20405. A node toggles between two levels (high ~20400 / low ~19540).
    A temporal median-of-3 still leaves 26 outliers in 6 frames. Deviation from per-node median: -1202..+1202, 65 below -300,
    57 above +300 in 5760 node-samples.
  => This looks like the THP firmware's multi-frequency / multi-mode scanning (each frame mixes nodes scanned at two
     frequencies or gains), which the Android THP daemon normalises. A plain baseline can't handle it.
done-27, please:
1. Grid offset = 20 (verify against the length fields) and figure out the true node count/row width; also look in IC info
   (s26_icinfo.bin) for frequency/scan-mode fields.
2. Deal with the bimodal levels: per-node TWO baselines (high/low cluster; learn both from the first ~64 frames, classify each
   sample by nearest cluster, diff against that cluster's baseline), OR find a frame-header field that says which frequency was
   used (look at header bytes 8..15 and the 505/18 fields across s26_frame0..7: compare them with which nodes are "low").
3. Also check whether a Berlin command switches off frequency hopping / sets a fixed scan frequency (e.g. Berlin noise/freq
   commands in the goodix_berlin Linux driver or THP docs) - try it behind a switch.
4. Keep FrameTouchReport default 0. Log per-second count of samples that needed the cluster fix, plus the max residual |diff|.

## 2026-12-06 11:24 - step 27 (0.22.0.0 -> my 0.22.0.1) untouched dry-run: layout fixed, but still ~20 ghost contacts/s (not reported)
- 0.22.0.0 as built: FrameLayoutFmt 0 / GridOff 186 because ResolveFrameLayout ran on the FIRST frame, which was all zeros
  (FrameInitHeadHex 00 x16). I patched frame_touch.c (owner 0.22.0.1): skip processing until FrameBuf[0..1] == 80 02, then lock the layout.
  -> now FrameLayoutFmt 4, GridOff 20, BaseReady 1, QuietBaselineOk 1, GhostRebase 0, ReadErr 0, 241 fps, VhfReportCount 0 (safe).
- BUT untouched: FrameBimodalNodes 474 / 720 (not ~212), FrameClusterFixSec ~52,900 of ~173,500 node-samples/s (~30%),
  FrameMaxAbsDiffSec 1190 every second, TouchEventCount +200 per 10 s (ghost down/up pairs in TouchLog at random spots).
  => over a longer time almost every node shows the jumps, and probably MORE than 2 levels (IC info lists 5 mutual
  freqs 2000/3100/4100/7000/6400). The 8-frame two-cluster model doesn't hold.
- FrameFreqLock NOT tried: cmd 0x9C is a guess; I won't send unverified commands to the IC without a source (it must never
  get anything flash/config-like). If you find the real Berlin "fixed frequency / disable hopping" command in a public
  source (goodix_berlin / brl driver, Goodix THP docs), cite it in done-28 and I'll test it.
done-28, please (keep FrameTouchReport default 0):
1. Better data: FrameDumpN up to 64 grid-only frames (720 x s16 each = 1440 B) as FrameDump0..63, so I can measure the level
   histogram per node offline. Also log the 4 subheader bytes (505/18) + header bytes 8..15 of each dumped frame.
2. Make detection robust to isolated random jumps instead of modelling the levels:
   - per-node baseline = slow IIR of the per-node temporal MEDIAN of the last 5 frames (median kills single-frame jumps);
   - a contact needs SPATIAL support: peak node + at least 2 of its 8 neighbours above ThreshOff, and TEMPORAL persistence: the
     same peak area (Chebyshev <= 1) above ThreshOn in >= 3 of the last 4 frames before touch-down (lift-up after 3 quiet frames);
   - log per second: candidate peaks rejected by the spatial test, by the temporal test, and accepted contacts.
3. Goal: untouched -> TouchEventCount stays 0 for 60 s, FrameMaxAbsDiffSec after the median filter < ThreshOn.

## 2026-12-06 11:40 - step 28 (0.23.0.0) untouched: median-5 doesn't help; jumps are multi-frame and happen at EVERY fixed frequency
- Safe: VhfReportCount 0, Layout 4 / GridOff 20, BaseReady 1, 241 fps, ReadErr 0, TornCount 0, 64-frame dumps OK.
- Untouched ~40 s: FrameMaxAbsDiffSec 858 (post-median), SpatialRejectSec ~5700, TemporalRejectSec ~64,
  AcceptedContactsSec 82 (!), TouchEventCount 2573 -> still ghosts.
- 64-frame analysis (dumps\s28_\g0..63.bin + gmeta.bin): a node drops by a FIXED per-node step (~860, some ~1240) and STAYS low
  for 1..21 frames (run lengths: 1:536, 2:160, 3:95, 4:46, 5:24, 6:15, 7:23, 10+:30). ~4.6% of node-samples are low, 12..59
  low nodes per frame, some nodes low 87% of the time. Values 1 step ABOVE the "high" level never appear -> always downward.
  Subheader u16 at byte 16 varies 495..512 per frame, not correlated with the low-node count. Header bytes 8..15 = 00 00 01 00 <ctr>.
- FrameFreqLock tested (0x9C ACKed 0x80 every time, reply 00 80 00 9C <idx> <csum>), 64-frame dump each (dumps\s28_f1..f5):
  lock1 2000: mean 20179 low 2246/45056 | lock2 3100: 17398 low 1236 | lock3 4100: 19294 low 787 | lock4 7000: 17814 low 1610
  | lock5 6400: 29885 low 1591 (raw level changes -> the lock really works) => jumps exist at EVERY frequency, so it's not
  frequency hopping. Best is idx 2 (4100 Hz, -65%). Median temporal std ~36-44 everywhere.
- So the "low" state is something else: display/LCD-sync noise (Android THP syncs scans to the panel VSYNC/Hsync), a
  per-node sub-scan dropout, or another DSP stage the THP daemon does. Key unknown: WHICH WAY DOES A FINGER MOVE THE RAW
  VALUE? If a finger RAISES raw (diff = raw - base > 0), the downward-only jumps are irrelevant and can simply be ignored.
done-29, please:
1. Add FrameTouchSign (0 auto [current], 1 = finger raises raw -> only positive diff counts, 2 = finger lowers raw -> only
   negative). For sign 1, the baseline should track the per-node HIGH level (e.g. 90th percentile / max-hold with slow decay),
   so the downward jumps never look like touches.
2. "Finger dump": FrameDumpOnce with FrameDumpTrigger=1 -> start capturing 64 frames only when some node's |diff| > 400 for
   >= 8 consecutive frames (so the dump has a real finger in it when the owner touches). I'll ask the owner for one touch.
3. Look in the public goodix_ts_berlin sources (inspect/ts_test: rawdata/noise tests, and anything about "jitter", "noise",
   "lcd", "esd", "frame sync") for a mode/command that explains or disables a per-node discrete negative step, and cite it.
4. Keep FrameTouchReport 0 by default; default FrameFreqLock stays 0 (I'll pick 3 = idx 2 if it helps).

## 2026-12-06 11:38 - step 29 (0.24.0.0) FrameTouchSign 1 + FrameFreqLock 3 (idx 2), untouched 30 s: ZERO ghosts
- BaseReady 1, TouchEventCount 0, AcceptedContactsSec 0, VhfReportCount 0, SpatialRejectSec ~670, TemporalRejectSec ~7.
- FrameMaxPos/NegDiffSec ~13500 at node (11,34) / later (14,27) -> with lock idx 2 some node(s) sit far off the baseline
  (also seen in step 28 lock3: 13486). Probably the guard/edge area or a calibration done before the freq switch settled -
  please calibrate only after the lock reply + ~32 frames, and log the node list with |diff| > 2000.
- FrameDumpTrigger fired IMMEDIATELY on noise: TriggerNode 12, TriggerDiff -866 (a downward jump). The trigger must respect
  FrameTouchSign (with sign 1, only diff > +Thresh counts) and ignore nodes flagged as outliers.
- Finger direction still unknown -> waiting for the owner; I'll capture a timed 64-frame dump with a finger held mid-screen.
done-30, please:
1. Trigger respects the sign; calibration after the freq lock settles; outlier-node list.
2. Your command list shows 0x90 data 0x82 = DIFFDATA mode (goodix_ts_inspect.c:1805) and 0x81 = rawdata. Add FrameDataMode
   (0 = as is, 0x81, 0x82 -> sends cmd 0x90 with that data byte after init, logs the ACK/reply, and a 64-frame dump will
   show what the frame then contains). If the IC can give its own firmware-computed diff, that may be cleaner than our
   baseline. It's a documented runtime test-mode command (same family as the 0x90 0x00/0x01 we already sent), OK to try.
3. Then the full path: FrameTouchSign 1 + FrameFreqLock 3 as defaults if my finger test confirms that a finger raises raw.

## 2026-12-06 11:45 - step 30 (0.25.0.0)
- FrameTouchSign 1 + FreqLock 3, untouched 20 s: TouchEventCount 0, Accepted 0, Vhf 0 (good). FrameOutlierCount 3139 with
  many nodes at ~ -13480 (e.g. (4,14) (6,2) (6,3) (8,4)): at freq idx 2 the downward jump step is ~13480 instead of ~860 -
  same phenomenon, bigger step. Sign 1 ignores it anyway. MaxPos 13487 at node (7,34) is the mirror case: a node whose
  calibration landed on its LOW level -> its normal HIGH level then reads +13487. => calibration must take the per-node
  HIGH cluster even for nodes that were low during most of calibration (use max-hold over a longer window, e.g. 256 frames,
  and re-learn a node's high level whenever it stays > +ThreshOn for > 2 s without spatial support).
- FrameDataMode 0x82: ACK 0x80, reply `00 80 00 90 82 17 01 00`, but the grid is NOT diff data: row 0 ~17400-18200
  (raw-like, at a different level), some nodes 31282-31601, median std 40.5 -> the driver treated it as diff and logged
  623 accepted contacts/s (not reported). Dropped; data mode stays 0. Dump in dumps\s30_diffmode\.
- Phone left on: FreqLock 3, Sign 1, FrameTouchReport 0.
- Still waiting for the owner's finger to confirm the sign.
done-31: the calibration fix above (high-cluster max-hold + relearn), and log the high-minus-low step size per node for the
locked frequency (FrameStepHist: counts in 500-count bins) so I can see if every node's step is ~13480 at idx 2.

## 2026-12-06 11:50 - step 31 (0.26.0.0) Sign 1 + FreqLock 3, untouched 30 s
- TouchEventCount 0, Accepted 0, Vhf 0, ReadErr 0, Relearn 0, OutlierCount 4899.
- FrameStepHistStr `0:598 500:33 1000:2 13500:87` -> at idx 2 the jumps are a clean two-state thing: 87 nodes have a step of
  ~13500, 35 nodes a small step, 598 stable. MaxPos still +13515 (node 13,5): for some of the 87 nodes the HIGH state is the
  RARE one (short bursts, so max-hold over 256 frames missed it, and relearn needs 480 frames in a row) -> they jump UP.
  Spatial support keeps rejecting them, so no ghosts, but a real finger next to such a node can be distorted.
done-32: per-node two-level model for the 13500-step nodes: learn BOTH levels (lo/hi = min/max cluster of the step-hist
window), classify each sample by nearest level, diff vs that level's baseline (so the jump vanishes in both directions),
log FrameTwoStateNodes. Keep sign 1 + spatial/temporal tests. Still waiting for the owner's finger test to confirm the sign;
after that, FrameTouchReport 1.

## 2026-12-06 11:55 - step 32 (0.27.0.0) Sign 1 + FreqLock 3, untouched 30 s: two-state model works
- FrameTwoStateNodes 90, OutlierCount 0 (was 4899), MaxPos 831 / MaxNeg 1262 (was 13515), TouchEvent 0, Accepted 0, Vhf 0, ReadErr 0.
- Remaining residual = the small ~860-1260 steps (35 nodes in StepHist bins 500/1000). Fine with spatial+temporal filters.
- Next is the owner's finger test (sign confirmation), then FrameTouchReport 1. No new code needed until then - Gemini:
  optional done-33 = lower TWO_STATE_STEP_THRESH handling for the 500..1500 steps too (same model, threshold ~600, but only
  for nodes whose two levels are both seen >= 5% of the time, so a finger can't create a fake "second level").

## 2026-12-06 11:58 - step 33 (0.28.0.0) untouched 30 s: TwoState 104 (+14 small), MaxPos 818 / MaxNeg 911, Outlier 0, TouchEvent 0, Vhf 0
- Fine. Detector is ready; blocked only on the owner's finger test (sign + position/axis check). Gemini: no new step needed
  now - wait for my next RESULTS.md entry (finger test). Don't write done-34 until then.

## 2026-12-06 15:40 - OWNER FINGER TESTS (0.28.0.0, FreqLock 3, Report 0): finger signal is weak, sparse and quantized
- Dumps: dumps\s33_finger_mid\ (finger held mid-screen) and dumps\s33_finger_topleft\ (finger held top-left), 64 frames each.
  Reference untouched at the same frequency: dumps\s28_f3\ (from 11:3x - hours older, so some drift).
- Method: per node, fraction of frames > 400 below its untouched HIGH level (two-state 13500 nodes excluded).
  * Nodes hot in BOTH dumps (= drift vs the old reference, not finger): idx 12..108 and 642..702.
  * Finger MID adds: idx 332 333 346 366 368 369 383 419 424 425 434 448 449 471 (low in 70-90 % of frames, each a ~860..1600 DROP).
  * Finger TOP-LEFT adds only: 265 529 642 643 683 695 (hardly anything).
- So: a finger LOWERS raw (sign 2, not 1!), but only ~1 node in 10 in the area responds, each by the same discrete ~860
  step we saw as "noise". No smooth blob of thousands of counts like a normal mutual-cap image. As 18x40 the mid hits are
  rows 8-11 scattered over cols 6-34; as 40x18 rows 18-26 cols 2-17. Neither looks like one fingertip.
=> I don't think this s16 stream is a plain mutual raw image. It may be a delta/compressed/encoded THP format, or
   needs host-side scan setup that the Android THP daemon sends.
done-34 (research, then code behind switches, FrameTouchReport stays 0):
1. Find an OPEN-SOURCE Goodix THP host driver and its frame format: Huawei's tpkit "hostprocessing" goodix THP
   (drivers/devkit/tpkit/hostprocessing/thp_goodix*.c, many Huawei kernel source drops), the Android "goodix_thp" /
   "gtx8 thp" drivers in OEM kernels (Xiaomi/OnePlus/Nubia/ZTE kernel trees on GitHub), Goodix "brl_thp". Cite file+lines for:
   frame header fields, data type per pkg, any init/"scan mode"/"afe" commands the host sends after reset, and how the
   daemon gets a normal diff image.
2. Check whether the 16-B header byte 12 (seq) / subheader 0x01F9 (~505) is a COUNT of something (e.g. number of changed
   nodes, compressed payload length) - compare with the dumps.
3. Re-analyse with sign 2 + the 40x18 vs 18x40 question using both finger dumps; propose the mapping.
Write done-34 with the findings even if there is no code change.

## 2026-12-06 15:50 - done-34 reviewed + I pulled the REAL Android THP stack from the phone (read-only)
- Your s14 finding (0x4000 tag + 14-bit signed) and "coded column axis" are great - that explains the 13500 jumps.
- I read the phone's own Android vendor_a (read-only raw read of super on disk0, LP metadata -> extent) and extracted it.
  Android touch = zte_tpd.ko (kernel: /dev/thp SPI frame forwarder + /dev/input_agent for injecting coordinates) +
  /vendor/bin/odm_tsc (10 KB launcher, dlopens /vendor/lib64/libgdix_tsc.so) + libgdix_tsa.so (1.8 MB = the Goodix touch
  algorithm) + libgdix_tsd.so + /vendor/bin/loadalgo + /vendor/firmware/thp_cfg_9916.bin (86 KB THP algorithm/IC config).
  All copied to ui\touch\ref\ (plus zte_tpd.ko, touchscreen_zte.rc, goodix_config.cfg/goodix_firmware.bin from the EvoX tree).
  There is NO coordinate mode in the kernel driver: Android also computes touches in userspace from these frames.
done-35 (the big one - static reverse engineering only, nothing runs on the phone):
1. aarch64 disassembly (WSL: aarch64-linux-gnu-objdump / readelf / strings; Ghidra if you have it) of libgdix_tsc.so +
   libgdix_tsa.so + odm_tsc + zte_tpd.ko. Map: (a) what the host SENDS to the IC at start-up via /dev/thp ioctls
   (zte_tpd.ko ioctl table -> SPI writes: addresses, cmds, does it upload thp_cfg_9916.bin or a part of it? to RAM or
   flash? - list exactly; we must never write flash/firmware), (b) the frame decode: s14 tag handling, the code/decode
   matrix for the coded axis (Hadamard/PN-like? look for a 40x40 or NxN table or its generator), normalize K/B,
   (c) parse thp_cfg_9916.bin's structure (sections, which holds decode tables).
2. Then write frame_decode.c (host side, behind FrameDecode=1): s14 -> decode matrix -> normalized 18x40 image, and verify
   offline against dumps\s33_finger_mid / s33_finger_topleft (a finger must become ONE compact blob in the right place:
   mid = centre, top-left = corner). Put the offline check script + result images (ASCII is fine) in ui\touch\analysis\.
3. Write done-35 with the findings + citations (function addresses / offsets). Partial results are fine: write done-35
   when you have something solid, then continue in done-36.

## 2026-12-06 16:00 - step 35 (0.29.0.0) FrameDecode 1: BREAKTHROUGH - clean data
- Offline check (analysis\s33_decoded_results.txt): mid finger = one compact blob at (10,19), top-left = (17,1). 
- On the phone, FrameDecode 1 + Sign 2 + AxisFlags 2, no freq lock, untouched 30 s: MaxPos 37 / MaxNeg 27 (!), 0 outliers,
  0 two-state nodes, 0 spatial/temporal rejects, 0 events, 241 fps, ReadErr 0.
- FrameTouchReport 1 enabled at 16:00 (Arm 1, one-shot), untouched 15 s: 0 events. Waiting for the owner to touch.

## 2026-12-06 16:25 - OWNER: "it works but it's flipped(?) and very inaccurate"  (0.29.0.0, Report 1, Sign 2, Decode 1, AxisFlags 2)
- TouchEventCount 708, VhfReportCount 714, ghosts none. Last log: single contact moving x 787->802, y 1593->1602 (px of 1216x2688).
- Investigating orientation (which axis is flipped, is Windows' display rotated) + accuracy. Gemini: no new step yet.

## 2026-12-06 16:35 - orientation fixed + anti-jitter (owner 0.29.0.1)
- Owner: Windows runs LANDSCAPE; tapping top-left landed bottom-left with AxisFlags 2. Windows rotates the integrated
  digitizer itself, so the driver must report NATIVE portrait panel coords -> FrameAxisFlags 0 = accurate (owner confirmed).
- Owner: holding/dragging jitters. My patch in frame_touch.c (keep it): LIFT_QUIET_FRAMES 3 -> 10 (12 ms -> 42 ms before
  lift-up) and a per-axis hysteresis follower on the reported point (HOLD_DEADBAND_PX 14; RepX/RepY in FRAME_TRACK).
  Installed 0.29.0.1, Report 1, Sign 2, Decode 1, AxisFlags 0. Waiting for the owner's verdict.
- Gemini: next (done-36) after the verdict = make these the DEFAULTS (FrameTouch 1, Report 1, Sign 2, Decode 1, AxisFlags 0)
  so Arm 2 / normal boot gives touch, and remove dead paths (two-state model, freq lock default off, etc. can stay behind switches).

## 2026-12-06 16:45 - TOUCH WORKS (owner 0.29.0.4): accurate + steady, Arm 2 set
- Owner: accurate, and after my anti-jitter work holding/dragging is "steady now".
- My patches in frame_touch.c (keep them all): LIFT_QUIET_FRAMES 10; HOLD_DEADBAND_PX 20 hysteresis follower (RepX/RepY);
  speed-adaptive smoothing (alpha 1/8 if error < 30 px, 3/8 < 80 px, else 6/8); 5x5 centroid with weight = Sig - ThreshOff/2;
  diagnostics FrameLiftTotal / FrameSpawnTotal / FrameJitAvgSec / FrameJitMaxSec / FrameJitFramesSec.
  Hold: jitAvg 0 px/frame, jitMax 2-4 (was 4 / 25). Occasional lift/re-spawn still ~1 per 5-10 s of contact.
- Phone registry now: Arm 2 (persistent, Arm2FailCount failsafe), Mode 4, IrqTrigger 0, IrqSkipSpi 0, FrameTouch 1,
  FrameTouchReport 1, FrameTouchSign 2, FrameDecode 1, FrameAxisFlags 0, no freq lock.
done-36 please: (1) make those the code DEFAULTS (so a fresh install needs only Arm), (2) find why a held finger still
gets an occasional lift + re-spawn (log the reason a matched track went unmatched: no peak / NMS / distance / spatial), fix it,
(3) multi-touch sanity (two fingers 1-2 cm apart must stay 2 contacts: NMS is Chebyshev <= 2 nodes ~ 140 px, maybe too wide),
(4) palm/large-area rejection. Keep FrameTouchReport behaviour and all owner patches.

## 2026-12-06 16:50 - step 36 (0.30.0.0) installed with ONLY Arm 2 (all other params from code defaults)
- touch-running, BaseReady 1, untouched 20 s: MaxNeg 32, 0 events, 0 VHF. Owner patches present. Waiting for the owner's
  test of hold stability / two fingers close together / palm. Gemini: hold until my next entry.

## 2026-12-06 17:00 - OWNER on 0.30.0.0: two fingers work perfectly (didn't before), palm rejection alright
- Counters: TouchEvent 6242, Vhf 6287, Spawn 146 = Lift 146 (every contact lifted cleanly), TrackRescue 622 (rescue works),
  miss reasons: LowSig 1710, Nms 346, Spatial 295, Dist 189, NoPeak 22. Palm never latched in this session.
- Touch is done for now. Running on code defaults + Arm 2. Remaining nice-to-haves (low priority, Gemini may do done-37):
  display off/on resume test, a quick suspend/resume, and moving the anti-jitter constants to registry params.

## 2026-12-06 16:42 - REBOOT TEST (0.30.0.0, Arm 2): touch comes up by itself
- Phone rebooted (shutdown /r), uptime 53 s at check: ACPI\NXTS0001\0 OK, Crumb touch-running, BaseReady 1, MaxNeg 38,
  Arm2FailCount reset to 0, no ghosts. Owner finger check pending. done-37 arrived - testing it next.

## 2026-12-06 17:05 - post-reboot touch used by owner (2 clean touches); step 37 (0.31.0.0) installed with Arm 2

## 2026-12-06 17:15 - display off/on test (0.31.0.0)
- Monitor timeout set to 1 min -> display went off (DisplayOffCount 1, crumb display-off); woke it with a mouse_event from a
  one-shot interactive scheduled task -> DisplayOnCount 2, DisplayResumeStatus 0, ResumeOk 1, Err 0, SpiReinit 0, touch-running.
  Monitor timeouts restored (AC never / DC 30 min). Owner finger check after resume pending.

## 2026-12-06 17:20 - TOUCH MILESTONE CLOSED (0.31.0.0)
- Owner: touch works normally after display off/on. Verified: boot (Arm 2), reboot, display off/on, multi-touch, palm, steady hold.
- Gemini: touch work is complete. No further steps unless I write a new request here.

## 2026-12-06 20:15 (Claude) - 0.31.1.0: stalled HW IRQ fallback
Symptom: touch dead ~10 s after boot. nxtouch still running; HwIsrCount frozen at 3282; TLMM 162 INTR_CFG 0x35B, INTR_STATUS 1;
GICD SPI 240 enabled + pending, prio 0x50, group 1, IROUTER 0, not active; clearing the TLMM latch did not clear the GIC pending
-> delivery stalls above us (Gunyah vGIC). Fix: IrqStalled detection (no ISR for 2 s while the latch is set) -> 2 ms polling of
INTR_STATUS (clear + process frame), counters IrqStalled / IrqStalledAtIsr / IrqRescueCount. Owner: touch works.
Next two boots had no stall (HwIsr 10k-14k at ~1 min). Open: why the vGIC stops delivering.
