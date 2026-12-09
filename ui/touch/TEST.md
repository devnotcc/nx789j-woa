# NX789J Touchscreen Test Runbook (`ui\touch\`)

Package to sign: `C:\zte\woa-redmagic\ui\touch\nxtouch\package\` (`nxtouch.sys`, `nxtouch.inf`) using `..\drivers\sign.ps1`.

---

## Install (on the phone over SSH PowerShell as Administrator)

```powershell
pnputil /add-driver .\nxtouch\nxtouch.inf /install
pnputil /create-device /hardwareid root\nxtouch /class HIDClass
# (Or: devcon install .\nxtouch\nxtouch.inf root\nxtouch)
```

> **Safety note:** The driver starts **disarmed** (`Arm = 0` by default) and will not touch hardware until `Arm = 1` (one-shot, auto-clears to 0) or `Arm = 2` (persistent) is set. Every first MMIO access flushes `Phase` to the registry via `ZwFlushKey`.

---

## Step 1: Read-Only Probe (`Mode = 1`, `done-1`)

```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 1
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, ProbeVote1, ProbeS4Cbcr, ProbeMahbCbcr, ProbeGpio48Cfg, ProbeGpio161Cfg, ProbeGpio161Io, ProbeGpio162Cfg, ProbeGpio162Io, ProbeSeClocked, ProbeFwRev, ProbeProtocol
```
Report all `Probe*` values into `ui\touch\RESULTS.md`.

---

## Step 2: SPI + Goodix GT9916 ID (`Mode = 2`, `done-2`)

```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 2
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, SpiInitStatus, InitFwRev, InitProtocol, InitSerClk, GoodixInitStatus, GoodixConfirmOk, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount
```
Expected: `SpiInitStatus = 0`, `InitProtocol = 1`, `GoodixConfirmOk = 1`, `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`.

---

## Step 5: SPI Diagnostics + Pinmux + M_IRQ_EN Fix (`Mode = 2`, `done-5`)

Update the driver first (`pnputil /add-driver .\nxtouch\nxtouch.inf /install`), then run `Mode = 2` with `Arm = 1`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 2
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, InitGpio48Cfg, InitGpio49Cfg, InitGpio50Cfg, InitGpio51Cfg, InitGpio161Cfg, InitGpio162Cfg, SpiTxCount, SpiRxCount, SpiErrCount, SpiFailReason, SpiFailMIrq, SpiFailSIrq, SpiFailGeniStat, SpiFailMCmd, SpiFailTxFifo, SpiFailRxFifo, SpiFailTxIdx, SpiFailRxIdx, SpiFailLen, GoodixConfirmOk, GoodixConfirmRx
```
Expected:
- `InitGpio48Cfg` = `0x87`, `InitGpio49..51Cfg` = `0x84` (funcsel 1 = `qup1_se4` per `pinctrl-sm8750.c`).
- `SpiTxCount > 0`, `SpiRxCount > 0`, `SpiErrCount = 0` (since `SE_GENI_M_IRQ_EN` is now enabled). If the IC is still unpowered, `GoodixConfirmOk` will be `0` with `00` or `FF` RX bytes.

---

## Step 6: Read-Only cmd-db & RPMh VRM Probe (`Mode = 5`, `done-6`)

```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 5
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, CmdDbLdob4Addr, CmdDbLdob14Addr, RpmhLdob4Mv, RpmhLdob4En, RpmhLdob4Mode, RpmhLdob4Stat, RpmhLdob14Mv, RpmhLdob14En, RpmhLdob14Mode, RpmhLdob14Stat
```
Expected: `CmdDbLdob4Addr = 0x40800`, `CmdDbLdob14Addr = 0x41900`, `RpmhLdob4Stat & 0x10000 != 0`, `RpmhLdob14Stat & 0x10000 != 0`.

---

## Step 7: RPMh LDO Votes + GT9916 Power-On + SPI ID (`Mode = 6`, `done-7`)

```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 6
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, PowerOnStatus, PowerLdob4Mv, PowerLdob4En, PowerLdob14Mv, PowerLdob14En, GoodixInitStatus, GoodixConfirmOk, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount
```
Expected: `PowerLdob4Mv = 1800`, `PowerLdob4En = 1`, `PowerLdob14Mv = 3200`, `PowerLdob14En = 1`, `GoodixConfirmOk = 1`, `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`. Once Step 7 passes, proceed to Step 3 (`Mode = 3`, `Arm = 2`).

---

## Step 8: GENI SPI FIFO PIO Fix + Power-On + Goodix ID (`Mode = 6`, `done-8`)

Update the driver (`pnputil /add-driver .\nxtouch\nxtouch.inf /install`), then run `Mode = 6` with `Arm = 1`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 6
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, InitTxFifoDepth, InitRxFifoDepth, PowerLdob4Mv, PowerLdob4En, PowerLdob14Mv, PowerLdob14En, GoodixInitStatus, GoodixConfirmOk, GoodixConfirmRx, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount, SpiFailReason, SpiFailMIrq, SpiFailGeniStat
```
Expected:
- `SpiTxCount > 0`, `SpiRxCount > 0`, `SpiErrCount = 0`
- `GoodixConfirmOk = 1` (`GoodixConfirmRx = AA AA AA AA AA AA AA AA`), `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`.
- Once Step 8 passes, proceed immediately to **Step 3** (`Mode = 3`, `Arm = 2`) below to enable HID touch over VHF!

---

## Step 9: GENI SE4 GSI / FIFO Diagnostics (`Mode = 6`, `done-9`)

Update the driver (`0.4.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, then run `Mode = 6` with `Arm = 1`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 6
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, PreIfDisableRo, PreFifoIfDisable, PreClkCtrlRo, PreDmaModeEn, PreGsiEventEn, PreIrqEn, PreMIrqEn, PreMIrqStat, PreGeniStat, PreMCmd0, PreIos, PostForceDefStat, PostIfDisableRo, PostDmaModeEn, PostGsiEventEn, PostIrqEn, PostMIrqEn, PostGeniStat, PostMCmd0, SpiFailReason, SpiFailMIrq, SpiFailGeniStat, SpiFailMCmd, SpiFailMCmdReadback, SpiFailIfDisable, SpiFailDmaMode, SpiFailMIrqEn, SpiFailIrqEn, SpiFailGsiEventEn, SpiFailSerClk, GoodixConfirmTxStatus, GoodixConfirmRxStatus, GoodixConfirmOk
```
What to look for:
- If `PreFifoIfDisable = 1` (`PreIfDisableRo & 1 != 0`): SE4 is locked to GSI-only mode, so FIFO PIO cannot accept commands and Step 10 will implement the polling GPI DMA path (`gpi_dma1`).
- If `PreFifoIfDisable = 0`: `PreGeniStat`, `PostForceDefStat`, `PostGeniStat`, `SpiFailMCmdReadback`, and `GoodixConfirmTxStatus` / `GoodixConfirmRxStatus` show whether a stale command or `GENI_FORCE_DEFAULT` left `M_GENI_CMD_ACTIVE` (`0x41`) set before `GeniSpiTransfer` started.

---

## Step 10: Polling GPI DMA Path + Power-On + Goodix ID (`Mode = 6`, `done-10`)

Update the driver (`0.5.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, then run `Mode = 6` with `Arm = 1`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 6
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, GpiScanEvStates, GpiScanCh0States, GpiScanCh1States, GpiGpiiId, GpiDmaPaLo, GpiDmaPaHi, GpiInitOk, GpiEvCntxt0, GpiCh0Cntxt0, GpiCh1Cntxt0, GpiErrorLog, PostDmaModeEn, PostGsiEventEn, PostIrqEn, PowerOnStatus, PowerLdob4Mv, PowerLdob4En, PowerLdob14Mv, PowerLdob14En, GoodixInitStatus, GoodixConfirmTxStatus, GoodixConfirmRxStatus, GoodixConfirmOk, GoodixConfirmRx, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount, GpiFailReason, GpiFailErrorLog, GpiFailSeGeniStat
```
Expected:
- `GpiInitOk = 1`, `PostDmaModeEn = 1`, `PostGsiEventEn = 0xF`, `PostIrqEn = 0`
- `SpiTxCount > 0`, `SpiRxCount > 0`, `SpiErrCount = 0`
- `GoodixConfirmOk = 1` (`GoodixConfirmRx = AA AA AA AA AA AA AA AA`), `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`.
- Once Step 10 passes, proceed immediately to **Step 3** (`Mode = 3`, `Arm = 2`) below to enable HID touch over VHF!

---

## Step 11: Read-Only apps_smmu Probe (`Mode = 7`) + Pre-Doorbell TRE Dumps (`done-11`)

Update the driver (`0.6.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, then run **Mode = 7** (completely read-only SMMU scan, zero SMMU/GPI writes):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 7
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, SmmuScr0, SmmuIdr0, SmmuIdr1, SmmuGfsr, SmmuGfarLo, SmmuGfarHi, SmmuGfsynr0, SmmuGfsynr1, SmmuNumSmrg, SmmuNumCb, SmmuPgSz, SmmuCbBaseOff, SmmuValidSmrCount, SmmuFreeSmrIdx, SmmuB6MatchCount, SmmuB6SmrIdx, SmmuB6SmrVal, SmmuB6S2crVal, SmmuB6S2crType, SmmuB6CbNdx, SmmuA3SmrIdx, SmmuA3SmrVal, SmmuA3S2crVal, SmmuB6CbSctlr, SmmuB6CbTtbr0Lo, SmmuB6CbTtbr0Hi, SmmuB6CbTcr, SmmuB6CbFsr, SmmuB6CbFarLo, SmmuB6CbFarHi
```
Note:
- `Mode = 7` is 100% read-only (zero SMMU writes, zero GPI writes) and will not trigger the DMA hard-reset.
- `Mode = 6` in `0.6.0.0` also logs pre-doorbell TRE dumps (`GpiPreTxTre0..2`, `GpiPreRxTre0`, `GpiPreEvCntxt0`, `GpiPreCh0Cntxt0`, `GpiPreCh1Cntxt0`, `GpiPreTxDbVal`, `GpiPreRxDbVal`) and flushes `gpi-pre-db` / `gpi-rx-db-rung` / `gpi-tx-db-rung` / `gpi-ev-seen` / `gpi-xfer-done`, though running `Mode = 7` first is recommended so we can decide the SMMU fix cleanly before ringing another doorbell.

---

## Step 12: SMMU Bypass SMR for SID 0xB6 + GPI DMA Goodix ID (`Mode = 8`, `done-12`)

Update the driver (`0.7.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, then run **Mode = 8** with `Arm = 1`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 8
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, SmmuExidEnable, SmmuValidIdx0, SmmuValidSmr0, SmmuValidS2cr0, SmmuValidIdx1, SmmuValidSmr1, SmmuValidS2cr1, SmmuValidIdx2, SmmuValidSmr2, SmmuValidS2cr2, SmmuValidIdx3, SmmuValidSmr3, SmmuValidS2cr3, SmmuValidIdx4, SmmuValidSmr4, SmmuValidS2cr4, SmmuClaimStatus, SmmuClaimIdx, SmmuClaimS2crWr, SmmuClaimS2crRd, SmmuClaimSmrWr, SmmuClaimSmrRd, GpiGpiiId, GpiInitOk, PowerOnStatus, GoodixInitStatus, GoodixConfirmTxStatus, GoodixConfirmRxStatus, GoodixConfirmOk, GoodixConfirmRx, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount
```
Expected:
- `SmmuClaimStatus = 0`, `SmmuClaimIdx = 5`, `SmmuClaimS2crRd == SmmuClaimS2crWr` (`TYPE = 1` bypass), `SmmuClaimSmrRd == SmmuClaimSmrWr` (`VALID | 0xB6`).
- `GpiInitOk = 1`, `SpiTxCount > 0`, `SpiRxCount > 0`, `SpiErrCount = 0`.
- `GoodixConfirmOk = 1` (`GoodixConfirmRx = AA AA AA AA AA AA AA AA`), `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`.
- Once Step 12 passes, proceed immediately to **Step 3** (`Mode = 3`, `Arm = 2`) to enable HID touch over VHF!

---

## Step 13: Read-Only SMMU Context Bank + Page-Table Walk (`Mode = 9`, `done-13`)

Update the driver (`0.8.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, then run **Mode = 9** (100% read-only, zero SMMU/CB/GPI writes):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 9
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, WalkTestPaLo, WalkTestPaHi, `
  Cb0Cbar, Cb0Cba2r, Cb0Sctlr, Cb0Tcr, Cb0Tcr2, Cb0Ttbr0Lo, Cb0Ttbr0Hi, Cb0Mair0, Cb0Fsr, Cb0WalkResult, Cb0WalkOutPaLo, Cb0WalkOutPaHi, `
  Cb1Cbar, Cb1Cba2r, Cb1Sctlr, Cb1Tcr, Cb1Tcr2, Cb1Ttbr0Lo, Cb1Ttbr0Hi, Cb1Mair0, Cb1Fsr, Cb1WalkResult, Cb1WalkOutPaLo, Cb1WalkOutPaHi, `
  Cb2Cbar, Cb2Cba2r, Cb2Sctlr, Cb2Tcr, Cb2Tcr2, Cb2Ttbr0Lo, Cb2Ttbr0Hi, Cb2Mair0, Cb2Fsr, Cb2WalkResult, Cb2WalkOutPaLo, Cb2WalkOutPaHi, `
  Cb3Cbar, Cb3Cba2r, Cb3Sctlr, Cb3Tcr, Cb3Tcr2, Cb3Ttbr0Lo, Cb3Ttbr0Hi, Cb3Mair0, Cb3Fsr, Cb3WalkResult, Cb3WalkOutPaLo, Cb3WalkOutPaHi, `
  Cb4Cbar, Cb4Cba2r, Cb4Sctlr, Cb4Ttbr0Lo, Cb5Cbar, Cb5Cba2r, Cb5Sctlr, Cb5Ttbr0Lo, Cb6Cbar, Cb6Cba2r, Cb6Sctlr, Cb7Cbar, Cb7Cba2r, Cb7Sctlr
```
What this tells us:
- Whether any UEFI CB (`0..3`) has `SCTLR.M = 0` or an identity page table covering Windows DDR (`Cb*WalkResult` = 1 or 2 with `WalkOutPa == WalkTestPa`).
- What `CBAR`/`CBA2R`/`SCTLR` look like on unused CBs (`4..7`) for Plan B if needed.
- Mode 8 also now refuses to ring GPI doorbells (`STATUS_ACCESS_DENIED`) if `SmmuClaimS2crRd` TYPE differs from the written TYPE.

---

## Step 14: SMMU Translate CB1 (`S2CR = 0x1`) + GPI DMA Goodix ID (`Mode = 8`, `done-14`)

Update the driver (`0.9.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, then run **Mode = 8** with `Arm = 1`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 8
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, LastStatus, SmmuClaimStatus, SmmuClaimIdx, SmmuClaimS2crWr, SmmuClaimS2crRd, SmmuClaimSmrWr, SmmuClaimSmrRd, SmmuClaimFail, GpiGpiiId, GpiInitOk, PowerOnStatus, GoodixInitStatus, GoodixConfirmTxStatus, GoodixConfirmRxStatus, GoodixConfirmOk, GoodixConfirmRx, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount, GpiFailReason, GpiFailErrorLog, GpiFailSeGeniStat
```
Expected:
- `SmmuClaimStatus = 0`, `SmmuClaimIdx = 5`, `SmmuClaimS2crRd = 0x1`, `SmmuClaimSmrRd = 0x800000B6`
- `GpiInitOk = 1`, `SpiTxCount > 0`, `SpiRxCount > 0`, `SpiErrCount = 0`
- `GoodixConfirmOk = 1` (`GoodixConfirmRx = AA AA AA AA AA AA AA AA`), `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`.
- Once Step 14 passes, proceed immediately to **Step 3** (`Mode = 3`, `Arm = 2`) to enable HID touch over VHF!

---

## Step 15: Persistent Crumbs + `GpiStop` Sub-Steps 1 / 2 / 3 (`Mode = 8`, `done-15`)

Update the driver (`0.10.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, and run `Mode = 8` with `Arm = 1` across `GpiStop = 1`, then `2`, then `3`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode    -Type DWord -Value 8
Set-ItemProperty $p -Name Arm     -Type DWord -Value 1
Set-ItemProperty $p -Name GpiStop -Type DWord -Value 1   # 1=init dump, 2=RX DB only, 3=RX+TX DB, 0=full
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, CrumbSeq, LastStatus, EffectiveGpiStop, SmmuClaimStatus, SmmuClaimS2crRd, SmmuClaimSmrRd, GpiGpiiId, GpiInitOk, GpiTxTre0Hex, GpiTxTre1Hex, GpiTxTre2Hex, GpiRxTre0Hex, GpiFirstEvHex, GpiDumpEvCntxt0, GpiDumpEvRp, GpiDumpCh0Cntxt0, GpiDumpCh0Rp, GpiDumpCh1Cntxt0, GpiDumpCh1Rp, GpiDumpErrorLog, GpiDumpTypeIrq, GpiDumpGlobIrq, GpiDumpGpiiIrq, GpiDumpSrcChIrq, GpiDumpSrcEvIrq, GpiDumpSeGeniStat, GpiDumpSeDmaMode, GpiDumpSeGsiEventEn
```
Notes:
- `Crumb` and `CrumbSeq` are only written while armed (`Arm = 1` or `2`), so even if a sub-step triggers a hard reset, `Crumb` and `CrumbSeq` survive reboot without being overwritten by `disarmed`.
- Start with `GpiStop = 1`, then `GpiStop = 2`, then `GpiStop = 3`.

---

## Step 16: Read-Only BCM Lookup (`Mode = 10`) + QUP1 BCM Votes & Full-Duplex GPI (`Mode = 8`, `done-16`)

Update the driver (`0.11.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, and run **Mode = 10** first (100% read-only `cmd-db` BCM address lookup):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 10
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, CrumbSeq, LastStatus, CmdDbBcmFoundCount, CmdDbBcmQup1Addr, CmdDbBcmCn1Addr, CmdDbBcmSn2Addr, CmdDbBcmSn0Addr, CmdDbBcmSh0Addr, CmdDbBcmMc0Addr, CmdDbBcmCn0Addr, CmdDbBcmSh1Addr, CmdDbBcmAcvAddr
```
Then wipe `Parameters` and run **Mode = 8** (`GpiStop = 0`, active-only QUP1 BCM votes + SMMU CB1 + full-duplex GPI DMA + Goodix ID):
```powershell
Set-ItemProperty $p -Name Mode    -Type DWord -Value 8
Set-ItemProperty $p -Name Arm     -Type DWord -Value 1
Set-ItemProperty $p -Name GpiStop -Type DWord -Value 0
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, CrumbSeq, LastStatus, BcmVoteStatus, BcmVoteCount, BcmVoteFailMask, SmmuClaimStatus, SmmuClaimS2crRd, SmmuClaimSmrRd, GpiInitOk, GpiRxTre0Hex, GpiTxTre0Hex, GpiTxTre1Hex, GpiTxTre2Hex, GpiFirstEvHex, PowerOnStatus, GoodixInitStatus, GoodixConfirmTxStatus, GoodixConfirmRxStatus, GoodixConfirmOk, GoodixConfirmRx, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount
```
Expected:
- `Mode = 10`: `CmdDbBcmFoundCount = 9` with valid `cmd-db` addresses.
- `Mode = 8`: `BcmVoteStatus = 0`, `BcmVoteCount = 9`, `BcmVoteFailMask = 0`, `SpiTxCount > 0`, `SpiRxCount > 0`, `SpiErrCount = 0`, `GoodixConfirmOk = 1`, `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`.
- Once Step 16 passes, proceed immediately to **Step 3** (`Mode = 3`, `Arm = 2`) to enable HID touch over VHF!

---

## Step 17: SMMU Claim for SID 0xB6 + SID 0xA3 -> CB1 (`Mode = 8`, `done-17`)

Update the driver (`0.12.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, then run **Mode = 8** (`GpiStop = 0`):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode    -Type DWord -Value 8
Set-ItemProperty $p -Name Arm     -Type DWord -Value 1
Set-ItemProperty $p -Name GpiStop -Type DWord -Value 0
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, CrumbSeq, LastStatus, BcmVoteStatus, BcmVoteCount, SmmuClaimIdx, SmmuClaimS2crRd, SmmuClaimSmrRd, SmmuClaimA3Idx, SmmuClaimA3S2crRd, SmmuClaimA3SmrRd, GpiInitOk, PowerOnStatus, GoodixInitStatus, GoodixConfirmOk, GoodixConfirmRx, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount
```
Expected:
- `SmmuClaimIdx = 5` (`S2crRd = 0x1`, `SmrRd = 0x800000B6`) and `SmmuClaimA3Idx = 6` (`S2crRd = 0x1`, `SmrRd = 0x800000A3`)
- `SpiTxCount > 0`, `SpiRxCount > 0`, `SpiErrCount = 0`, `GoodixConfirmOk = 1`, `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`.
- Once Step 17 passes, proceed immediately to **Step 3** (`Mode = 3`, `Arm = 2`) to enable HID touch over VHF!

---

## Step 18: Goodix FW 28B + IC Info (`Mode = 8`) & HID Touch via VHF (`Mode = 3`, `done-18`)

Update the driver (`0.13.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, and verify **Mode = 8** (`GpiStop = 0`):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode    -Type DWord -Value 8
Set-ItemProperty $p -Name Arm     -Type DWord -Value 1
Set-ItemProperty $p -Name GpiStop -Type DWord -Value 0
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, LastStatus, GoodixConfirmOk, GoodixFwCsumOk, GoodixIcInfoLen, GoodixIcCsumOk, GoodixIcDrvSen, GoodixIcMiscOff, GoodixTouchAddr, GoodixCmdAddr, SpiTxCount, SpiRxCount, SpiErrCount
```
Expected: `GoodixConfirmOk = 1`, `GoodixFwCsumOk = 1`, `GoodixIcCsumOk = 1`, `GoodixTouchAddr != 0`, `SpiErrCount = 0`.

Then run **Step 3: HID Touch via VHF (`Mode = 3`, `Arm = 2`)** right below:
```powershell
Set-ItemProperty $p -Name Mode -Type DWord -Value 3
Set-ItemProperty $p -Name Arm  -Type DWord -Value 2
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-PnpDevice -Class HIDClass | Where-Object { $_.Status -eq "OK" } | Format-Table FriendlyName, InstanceId, Status
Get-ItemProperty $p | Select-Object Phase, Crumb, LastStatus, VhfCreateStatus, GoodixTouchAddr, TouchIrqCount, TouchEventCount, TouchErrCount, VhfReportCount, SpiTxCount, SpiErrCount
```
Note: `Mode = 3` (and `Mode = 4`) keeps the QUP1 BCM votes + both SMR claims (`0xB6` and `0xA3` -> CB1) and re-applies them automatically on every start/reboot.

---

## Step 19: Idle-IRQ Diagnostics + Event Ack + TouchLog Ring + Arm-2 Guard (`Mode = 3`, `done-19`)

Update the driver (`0.14.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, and run **Mode = 3** with `Arm = 2` (now protected by `Arm2FailCount` auto-disarm after 2 failed boots):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 3
Set-ItemProperty $p -Name Arm  -Type DWord -Value 2
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, LastStatus, Arm, Arm2FailCount, VhfCreateStatus, IrqPinLevel, IrqLowPolls, IrqEdgeCount, TouchIrqCount, EvTypeTouch, EvTypeRequest, EvTypeOther, EvTypeEmpty, LastPollHdrHex, LastEventHdrHex, TouchEventCount, TouchErrCount, VhfReportCount, TouchLogIdx, TouchLog
```
To decode `TouchLog` (8 entries of `{ UCHAR Id, Tip; USHORT X, Y, Seq }`, 8 bytes each) in PowerShell:
```powershell
$b = (Get-ItemProperty $p).TouchLog
if ($b) { for ($i=0; $i -lt 8; $i++) {
  $o = $i*8
  [PSCustomObject]@{ Slot=$i; Id=$b[$o]; Tip=$b[$o+1]; X=[BitConverter]::ToUInt16($b,$o+2); Y=[BitConverter]::ToUInt16($b,$o+4); Seq=[BitConverter]::ToUInt16($b,$o+6) }
} }
```

---

## Step 20: Edge-Only Polling + Mode 4 HW IRQ / Fallback + Modern Standby (`done-20`)

Update the driver (`0.15.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, and test **Mode = 4** (`Arm = 2` with the boot-loop guard, or `Arm = 1` first):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 4
Set-ItemProperty $p -Name Arm  -Type DWord -Value 2
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" -or $_.InstanceId -like "ACPI\NXTS0001*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, LastStatus, Arm, Arm2FailCount, HwIrqConnected, HwIrqVector, IrqModeActive, IrqFallbackPolling, HwIsrCount, TouchIrqCount, IrqEdgeCount, IrqLowPolls, DisplayOffCount, DisplayOnCount, D0EntryCount, D0ExitCount, TouchEventCount, VhfReportCount, TouchLogIdx
```
Expected:
- On `root\nxtouch` (no ACPI interrupt): `HwIrqConnected = 0`, `IrqFallbackPolling = 1`, and `TouchIrqCount == IrqEdgeCount` (~3/s idle instead of ~15/s).
- Once `dsdt_nxtouch.dsl` (`ACPI\NXTS0001`, TLMM summary IRQ GSIV `0x000000F0`) is merged into DSDT: `HwIrqConnected = 1`, `IrqModeActive = 1`, `HwIsrCount` increments on each falling edge.
- Across display off / Modern Standby and display on: `DisplayOffCount` / `DisplayOnCount` (and `D0ExitCount` / `D0EntryCount`) increment and touch resumes cleanly without re-arming or crashing.

---

## Step 21: Read-Only TLMM IRQ Scan (`Mode = 11`) + HID Lift-Up Fix (`done-21`)

Update the driver (`0.16.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, and run **Mode = 11** (100% read-only TLMM interrupt scan across GPIOs `0..209`, skipping reserved GPIOs `40..43, 74`):
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 11
Set-ItemProperty $p -Name Arm  -Type DWord -Value 1
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" -or $_.InstanceId -like "ACPI\NXTS0001*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, LastStatus, TlmmGpio162IntrCfg, TlmmGpio162IntrStat, TlmmIrqEnabledCount, TlmmIrqPendingCount, TlmmIrqApssEnabledCount, TlmmIrqLoggedCount, TlmmIrq0, TlmmIrq1, TlmmIrq2, TlmmIrq3, TlmmIrq4, TlmmIrq5, TlmmIrq6, TlmmIrq7
```
What this tells us:
- Whether any UEFI-enabled GPIO has `INTR_CFG` bit 0 set + APSS target (`tgt = 3`) or pending `INTR_STATUS` before installing the shared GSIV `0xF0` DSDT entry.
- `Mode = 3` and `Mode = 4` also now emit explicit `TipSwitch = 0` lift-up reports for every released contact ID (with last `X/Y`) and clamp `Width <= 255`.

---

## Step 22: SM8750 `TLMM_INTR_CFG` Fix (`bit 8` target + polarity) for Mode 4 HW IRQ (`done-22`)

Update the driver (`0.17.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`), wipe `Parameters`, and test **Mode = 4** on `ACPI\NXTS0001`:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode       -Type DWord -Value 4
Set-ItemProperty $p -Name Arm        -Type DWord -Value 1
Set-ItemProperty $p -Name IrqTrigger -Type DWord -Value 0   # 0 = falling edge (default), 1 = level-low
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ACPI\NXTS0001*" -or $_.InstanceId -like "ROOT\NXTOUCH*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Get-ItemProperty $p | Select-Object Phase, Crumb, LastStatus, HwIrqConnected, HwIrqVector, IrqModeActive, Tlmm162IntrCfgPost, Tlmm162IntrStatPost, Tlmm162IntrStatLow, HwIsrCount, HwIsrNotOursCount, TouchIrqCount, IrqEdgeCount, IrqLowPolls, EvTypeEmpty, TouchEventCount, VhfReportCount
```
Expected:
- `Tlmm162IntrCfgPost = 0x35B` (`TARGET = 3 << 8`, `WAKEUP_ENABLE = 0`, `RAW_STATUS_EN = 1`, `DECT = 2 << 2`, `POL = 1 << 1`, `ENABLE = 1`, `WAKEUP_PRESENT(RO) = 1 << 6`).
- `HwIsrCount` increments on each falling edge (`HwIsrCount >= TouchIrqCount`), and `HwIrqVector = 2560` handles GSIV `0xF0` cleanly without an IRQ storm.
- If needed, set `IrqTrigger = 1` to test level-low (`Tlmm162IntrCfgPost = 0x351`).

---

## Step 23: HW IRQ 240/s Retrigger Diagnostics (`Mode = 4`, `done-23`)

Update the driver (`0.18.0.0`, `pnputil /add-driver .\nxtouch\nxtouch.inf /install`, keeping `NxtouchIsrDpc`), wipe `Parameters`, and test:
1. **Default (`IrqTrigger = 0`, `IrqSkipSpi = 0`)**:
```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode       -Type DWord -Value 4
Set-ItemProperty $p -Name Arm        -Type DWord -Value 1
Set-ItemProperty $p -Name IrqTrigger -Type DWord -Value 0
Set-ItemProperty $p -Name IrqSkipSpi -Type DWord -Value 0
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ACPI\NXTS0001*" }
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
Start-Sleep 10
Get-ItemProperty $p | Select-Object Phase, LastStatus, EffectiveIrqTrigger, EffectiveIrqSkipSpi, HwIsrCount, HwIsrNotOursCount, IsrPinLowCount, IsrPinHighCount, IsrStatAfterClrNonZero, IsrRateHistStr, TouchIrqCount, IrqEdgeCount, EvTypeEmpty, TouchEventCount
```
2. **Isolate SPI vs IC-autonomous pulses (`IrqSkipSpi = 1`)**: set `IrqSkipSpi = 1`, restart, sleep 10 s, read the same keys. If `HwIsrCount` drops from ~240/s to ~3/s, our SPI read is causing the IC to pulse INT again; if it stays ~240/s, the TLMM status/edge clear is retriggering.
3. **Test level-low (`IrqTrigger = 1`, `IrqSkipSpi = 0`)**: ISR masks `TLMM_INTR_CFG` bit 0 until `GoodixPollTouch` finishes, then re-arms it.

---

## Step 3: HID Touch via VHF (`Mode = 3`, `done-3`)

```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Mode -Type DWord -Value 3
Set-ItemProperty $p -Name Arm  -Type DWord -Value 2   # persistent once Step 2 passed
Restart-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false
```
Check Device Manager / PowerShell:
```powershell
Get-PnpDevice -Class HIDClass | Where-Object { $_.Status -eq "OK" } | Format-Table FriendlyName, InstanceId, Status
Get-ItemProperty $p | Select-Object Phase, VhfCreateStatus, TouchIrqCount, TouchEventCount, TouchErrCount, VhfReportCount
```
Touch the screen and verify:
1. `TouchEventCount` and `VhfReportCount` increment.
2. Windows shows "HID-compliant touch screen" under Human Interface Devices.
3. Tap, drag, multi-touch (2+ fingers), and the Windows 11 on-screen touch keyboard work.

---

## Step 4: ACPI + IRQ + Modern Standby (`Mode = 4`, `done-4`)

1. Merge `ui\touch\dsdt_nxtouch.dsl` (`Device (NXTS)`, `_HID "NXTS0001"`) into the DSDT and remove the `root\nxtouch` devnode.
2. Set `Mode = 4`, `Arm = 2`, restart device.
3. Verify `EvtDeviceD0Exit` / `EvtDeviceD0Entry` cleanly stop/restart touch across Modern Standby display off/on.

---

## Step 24: Raw Frame Diagnostics + Runtime Coordinate-Mode Command Test (`Mode = 12`, `0.19.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.19.0.0`).

### Pass 1 — Read-only raw frame observation (`FrameCmdTest = 0`)
1. Set `Mode = 12`, `FrameCmdTest = 0`, `Arm = 2`, restart `ACPI\NXTS0001`.
2. Leave screen untouched for ~5 s, then tap/drag on the screen for ~5 s.
3. Dump `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters` and check:
   - `GoodixFrameHeadLen`, `GoodixMutualStructLen`, `GoodixSelfStructLen`, `GoodixMutualRawAddr`, `GoodixMutualDiffAddr`, `GoodixIcMiscRaw`
   - `FrameReadCount`, `FrameRateSec`, `FrameHdr16Hex`, `FrameLast64`
   - `FrameChangedBytesSec`, `FrameMaxDeltaSec`, `FramePeakChangedBytes`, `FramePeakMaxDelta`, `FrameMinS16Sec`, `FrameMaxS16Sec`
   - `FrameTouchNonZeroCount`, `FrameLastTouchHdrHex`

### Pass 2 — Runtime coordinate-mode command test (RAM-only via `CmdAddr`, no flash writes)
Repeat Pass 1 with `Mode = 12` and each of:
- `FrameCmdTest = 1`: `cmd = 0x90, data[0] = 0x00, len = 5` (Berlin-D exit frame/raw mode)
- `FrameCmdTest = 2`: `cmd = 0x00, len = 4` (classic normal/coord mode)
- `FrameCmdTest = 3`: `cmd = 0x90, data[0] = 0x01, len = 5` (alternate Berlin-D mode 1)

Check `GoodixCmdStatus`, `GoodixCmdAck` (`0x80` = accepted), `GoodixCmdReplyHex`, `FrameRateSec`, and whether `FrameTouchNonZeroCount` increments when touching.

---

## Step 25: Plan B — Host-Side Frame Processing -> VHF HID (`Mode = 4`, `FrameTouch = 1`, `0.20.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.20.0.0`).

1. Ensure `IrqSkipSpi = 0`, `IrqTrigger = 0`, `Mode = 4`, `FrameTouch = 1`, `Arm = 2` (optional tuning: `FrameDecim = 2` for 120 Hz, `FrameThreshOn = 120`, `FrameThreshOff = 70`, `FrameAxisFlags = 0`, `FrameDiffSign = 0`).
2. Restart `ACPI\NXTS0001`. Keep the screen untouched for ~1 s so the 32-frame baseline finishes (`FrameBaseReady = 1`).
3. Tap, drag, and multi-touch on the screen.
4. Check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
   - `FrameLayoutFmt`, `FrameReadLen`, `FrameGridOff`, `FrameGridIsDiff`, `FrameInitHeadHex`, `MutualDiffProbeHex`, `MutualDiffMaxAbs`
   - `FrameBaseReady`, `FrameBaseMin`, `FrameBaseMax`, `FrameAutoSign`
   - `FrameProcRateSec`, `FrameReadErrCount`, `FrameMaxAbsDiffSec`, `FrameMaxDiffSignedSec`, `FrameMaxDiffNodeSec` (`(row << 16) | col`), `FramePeakAbsDiffAllTime`, `FramePeakNodeAllTime`, `FrameActiveContacts`
   - `TouchEventCount`, `VhfReportCount`, `TouchLog`
5. Headless grid dump: set `FrameDumpOnce = 1` (while touching or idle) -> driver writes `FrameDiffGrid` and `FrameRawGrid` (`DrvNum * SenNum * 2` bytes `REG_BINARY`), increments `FrameDumpCount`, and resets `FrameDumpOnce = 0`.
6. Axis orientation tuning (if cursor X/Y is swapped or inverted): set `FrameAxisFlags` bitmask (`1` = swap drv/sen, `2` = flip X, `4` = flip Y).

---

## Step 26: Safe Dry-Run + IC_INFO + 8-Frame Consecutive Dump (`Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `0.21.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.21.0.0`).

1. Set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0` (safe dry-run: computes & logs contacts, sends **0** VHF reports to Windows), `FrameDecim = 1`, `FrameDumpN = 8`, `Arm = 2`, restart `ACPI\NXTS0001`.
2. Check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
   - `DrvNum`, `SenNum`, `GoodixIcInfoRaw` (244 B `REG_BINARY`)
   - `FrameLayoutFmt`, `FrameReadLen`, `FrameGridOff`, `FrameQuietBaselineOk`, `FrameGhostRebaseCount`, `FrameActiveContacts`, `TouchLog`
3. Trigger consecutive full-frame capture: set `FrameDumpOnce = 1` (first untouched, optionally again while touching).
4. Wait ~1 s, then check:
   - `FrameDumpLen`, `FrameDumpTornCount`, `FrameDumpCountersStr` (`k:startCnt->endCnt` for frames `0..7`)
   - `FrameDump0`..`FrameDump7` (`REG_BINARY`, full `FrameReadLen` bytes each)
5. Only once `FrameQuietBaselineOk = 1` and `FrameActiveContacts = 0` when untouched, set `FrameTouchReport = 1` to enable VHF HID reporting.

---

## Step 27: Grid Offset 20 + Two-Cluster Bimodal Baseline (`Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `0.22.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.22.0.0`).

1. **Untouched dry-run (`FrameTouchReport = 0`)**: set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `FrameFreqLock = 0`, `Arm = 2`, restart `ACPI\NXTS0001`. Leave untouched ~2 s (`128` frames calibration + `120` frames quiet check).
2. Check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
   - `FrameLayoutFmt` (expect `4`), `FrameGridOff` (expect `20`), `FrameBaseReady` (expect `1`), `FrameBimodalNodes`, `FrameClusterFixSec`, `FrameMaxAbsDiffSec` (expect `< 120` untouched), `FrameQuietBaselineOk` (expect `1`), `FrameActiveContacts` (expect `0`).
3. **Optional fixed-frequency test**: set `FrameFreqLock = 1` (`cmd = 0x9C, idx = 0`, or `2..5` for `2000/3100/4100/7000/6400`), restart, and check `FrameFreqLockStatus`, `FrameFreqLockAck`, `FrameBimodalNodes`, and `FrameMaxAbsDiffSec`.
4. **Owner touch dry-run**: with `FrameTouchReport = 0`, tap/drag a finger and verify `FrameMaxAbsDiffSec` rises cleanly, `TouchLog` records contacts, and `FrameActiveContacts` returns to `0` on lift-up.
5. **Enable Windows touch**: set `FrameTouchReport = 1` (plus `FrameAxisFlags` if axes need swap/flip) and test tap, drag, and multi-touch.

---

## Step 28: Median-5 + Spatial/Temporal Detector + 64-Frame Dump (`Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `0.23.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.23.0.0`).

1. **Untouched 60 s stability check (`FrameTouchReport = 0`)**: set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `FrameFreqLock = 0`, `Arm = 2`, restart `ACPI\NXTS0001`.
2. Leave untouched for 60 s and check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
   - `FrameLayoutFmt = 4`, `FrameGridOff = 20`, `FrameBaseReady = 1`, `FrameQuietBaselineOk = 1`
   - `TouchEventCount` (target: `0`), `FrameMaxAbsDiffSec` (post-median, target: `< 200`), `FrameSpatialRejectSec`, `FrameTemporalRejectSec`, `FrameAcceptedContactsSec` (`0`), `VhfReportCount` (`0`).
3. **64-frame grid-only dump**: set `FrameDumpOnce = 1` (default `FrameDumpN = 64`), wait ~1 s, then check:
   - `FrameDumpNActual` (`64`), `FrameDumpLen` (`1440`), `FrameDumpTornCount` (`0`), `FrameDumpCountersStr`
   - `FrameDump0`..`FrameDump63` (`1440` B each) + `FrameDumpMeta` (`64 * 12` = `768` B: header `8..15` + subheader `16..19` per frame).
4. **Optional fixed-frequency test** (upstream citation in `done-28`): set `FrameFreqLock = 1` (`cmd = 0x9C, data[0] = 0`, or `2..5`), restart, and compare `FrameMaxAbsDiffSec`.

---

## Step 29: `FrameTouchSign` + High-Level Baseline + Touch-Triggered Finger Dump (`0.24.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.24.0.0`). Defaults remain safe (`FrameTouchReport = 0`, `FrameFreqLock = 0`).

1. **Untouched test with `FrameTouchSign = 1`** (finger raises raw): set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `FrameTouchSign = 1`, `Arm = 2`, restart `ACPI\NXTS0001`.
   - Leave untouched ~10–30 s and check `FrameMaxPosDiffSec` vs `FrameMaxNegDiffSec`, `FrameAcceptedContactsSec`, `TouchEventCount`.
2. **Touch-triggered 64-frame finger dump**: set `FrameDumpTrigger = 1` (and optional `FrameDumpThresh = 400`), then set `FrameDumpOnce = 1`.
   - Verify `FrameDumpArmed = 1` while untouched.
   - Ask the owner to tap/hold one finger on the screen (~0.5 s).
   - Once any node has `|diff| > 400` for `>= 8` consecutive frames, `FrameDumpArmed` clears to `0`, `FrameDumpTriggerNode` / `FrameDumpTriggerDiff` record the trigger, and `FrameDump0..63` + `FrameDumpMeta` are flushed!

---

## Step 30: Sign-Aware Trigger + Post-Lock Settle + `FrameDataMode` (`0x90 0x81/0x82`) (`0.25.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.25.0.0`). Defaults remain safe (`FrameTouchReport = 0`, `FrameFreqLock = 0`, `FrameDataMode = 0`).

1. **Outlier & settle check**: set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `FrameTouchSign = 1`, `FrameFreqLock = 3`, `FrameDataMode = 0`, `Arm = 2`, restart `ACPI\NXTS0001`.
   - Leave untouched ~5 s and check `FrameOutlierCount` and `FrameOutlierNodesStr` (`|diff| > 2000`).
2. **Sign-aware finger dump**: set `FrameDumpTrigger = 1`, `FrameDumpThresh = 400`, then `FrameDumpOnce = 1`.
   - Confirm `FrameDumpArmed = 1` stays armed while untouched (does not trip on `-866` drops or `> 6000` glitch nodes).
   - Owner touches/holds one finger mid-screen -> captures `FrameDump0..63` + `FrameDumpMeta` and logs `FrameDumpTriggerNode` / `FrameDumpTriggerDiff`.
3. **Optional firmware diffdata test**: set `FrameDataMode = 0x82` (or `0x81` rawdata), `FrameDumpTrigger = 0`, restart, check `FrameDataModeStatus` / `FrameDataModeAck` (`0x80`), and run `FrameDumpOnce = 1` to inspect whether the IC outputs clean firmware-computed diff.

---

## Step 31: 256-Frame Max-Hold Calibration + Solo Re-Learn + `FrameStepHist` (`0.26.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.26.0.0`). Defaults remain safe (`FrameTouchReport = 0`, `FrameFreqLock = 0`, `FrameDataMode = 0`).

1. Set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `FrameTouchSign = 1`, `FrameFreqLock = 3`, `FrameDataMode = 0`, `Arm = 2`, restart `ACPI\NXTS0001`.
2. Leave untouched ~5 s (32 settle frames + 256 max-hold calibration frames + ~2 s re-learn window) and check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
   - `FrameBaseReady = 1`, `FrameMaxPosDiffSec` (target: `< 200`, no `+13487` spikes), `FrameRelearnCount`, `TouchEventCount = 0`.
   - `FrameStepHist` (`REG_BINARY`, 32 × 500-count bins) and `FrameStepHistStr` (`"<step_lo>:<node_count> ..."`).
3. With `FrameDumpTrigger = 1`, `FrameDumpThresh = 400`, `FrameDumpOnce = 1`: confirm `FrameDumpArmed = 1` stays armed untouched, then capture when the owner touches.

---

## Step 32: Per-Node Two-Level Model for ~13,500-Step Nodes (`0.27.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.27.0.0`). Defaults remain safe (`FrameTouchReport = 0`, `FrameFreqLock = 0`, `FrameDataMode = 0`).

1. Set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `FrameTouchSign = 1`, `FrameFreqLock = 3`, `Arm = 2`, restart `ACPI\NXTS0001`.
2. Leave untouched ~5 s and check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
   - `FrameBaseReady = 1`, `FrameTwoStateNodes` (~87), `FrameMaxPosDiffSec` / `FrameMaxNegDiffSec` (no ~13,500 spikes), `FrameOutlierCount` (expect `0`), `TouchEventCount = 0`.
3. When the owner touches a finger (`FrameTouchReport = 0`, or with `FrameDumpTrigger = 1`, `FrameDumpOnce = 1`), verify `FrameMaxPosDiffSec` vs `FrameMaxNegDiffSec` to confirm finger polarity, then set `FrameTouchReport = 1` for Windows HID input.

---

## Step 33: Two-Level Model for Small `600..5999` Steps (`0.28.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.28.0.0`). Defaults remain safe (`FrameTouchReport = 0`, `FrameFreqLock = 0`, `FrameDataMode = 0`).

1. Set `Mode = 4`, `FrameTouch = 1`, `FrameTouchReport = 0`, `FrameTouchSign = 1`, `FrameFreqLock = 3`, `Arm = 2`, restart `ACPI\NXTS0001`.
2. Leave untouched ~5 s and check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
   - `FrameTwoStateNodes`, `FrameTwoStateSmallNodes` (~35), `FrameMaxPosDiffSec`, `FrameMaxNegDiffSec` (expected to drop well below `~1262`), `TouchEventCount = 0`.
3. Once owner finger test confirms polarity, set `FrameTouchReport = 1` for Windows HID input.

---

## Step 35: `gdix_decrypt` Frame Decoder (`FrameDecode = 1`, `FrameTouchSign = 2`, `FrameAxisFlags = 2`, `0.29.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.29.0.0`).

1. **Dry-run (`FrameTouchReport = 0`)**: set `Mode = 4`, `FrameTouch = 1`, `FrameDecode = 1`, `FrameTouchSign = 2` (finger lowers decoded raw), `FrameAxisFlags = 2` (flip X: row 17 -> left `X=0`, row 0 -> right `X=1215`), `FrameFreqLock = 3` (or `0`), `FrameTouchReport = 0`, `Arm = 2`, restart `ACPI\NXTS0001`.
2. Leave untouched ~5 s and verify `FrameTwoStateNodes = 0`, `FrameMaxNegDiffSec < 150`, `TouchEventCount = 0`.
3. Owner touches/drags mid-screen and corners: check `TouchLog` shows clean single-finger coordinates (`MID ~ (511, 1302)`, `TOPLEFT ~ (30, 39)`).
4. **Live Windows touch**: set `FrameTouchReport = 1` (and restart or let worker pick it up on next start) and test tap, drag, multi-touch, and on-screen keyboard!

---

## Step 36: Production Defaults, Held-Finger Lift Fix, Valley NMS & Palm Rejection (`0.30.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.30.0.0`).

1. **Fresh-default test (only `Arm` needed)**:
   - On a clean `Parameters` key (or deleting `Mode`, `FrameTouch`, `FrameTouchReport`, `FrameTouchSign`, `FrameDecode`, `FrameAxisFlags`, `FrameFreqLock`, `FrameDataMode`), set **only** `Arm = 2` (or `Arm = 1` for one-shot) and restart `ACPI\NXTS0001`.
   - Verify `EffectiveMode = 4`, `EffectiveFrameTouch = 1`, `EffectiveFrameTouchReport = 1`, `EffectiveFrameTouchSign = 2`, `EffectiveFrameDecode = 1`, `FrameAxisFlags = 0`, `EffectiveFrameFreqLock = 0`, `EffectiveFrameDataMode = 0`, `EffectiveFrameNmsDist = 0`, `EffectiveFramePalmNodes = 55`.
   - (Dry-run switch `FrameTouchReport = 0` still suppresses VHF reporting if explicitly set.)
2. **Held-finger 10 s hold test**:
   - Hold one finger steady for ~10 s; verify `FrameLiftTotal` stays `1` (only the final lift-up) and `FrameSpawnTotal` stays `1` (no mid-hold lift/re-spawn).
   - Check `FrameTrackRescueTotal` and miss/lift diagnostics (`FrameMissNoPeak`, `FrameMissSpatial`, `FrameMissNms`, `FrameMissDist`, `FrameMissLowSig`, `FrameLiftLastReason`, `FrameLiftLastSig`, `FrameLiftLastPeak`).
3. **Multi-touch 1–2 cm separation test**:
   - Place two fingers ~1–2 cm apart (parallel and pinch); verify Windows sees 2 separate contacts (`FrameActiveContacts = 2`) without merging, and a single broad thumb stays 1 contact.
   - Optional override: `FrameNmsDist` (`0` = valley-aware default, `1` = strict Chebyshev `<= 1`, `2` = legacy `<= 2`).
4. **Palm / large-area rejection test**:
   - Lay a palm or cheek across the screen; verify all contacts lift cleanly (`FramePalmActive = 1`, `FramePalmRejectSec > 0`, `FrameMaxBlobNodesSec >= 55`, `FrameActiveContacts = 0`).
   - Optional override: `FramePalmNodes` (default `55`, `0` = disabled).

---

## Step 37: Robust Display Off/On Resume & Registry Anti-Jitter Params (`0.31.0.0`)

Install updated `nxtouch\package\nxtouch.inf` + `nxtouch.sys` (`0.31.0.0`).

1. **Display off/on & Modern Standby resume test**:
   - Press power button to turn display off, wait ~5 s, then press power button to wake display on.
   - Verify touch resumes immediately without needing device restart, and check `HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters`:
     - `DisplayOffCount >= 1`, `DisplayOnCount >= 1`, `DisplayResumeStatus = 0`, `DisplayResumeOkCount >= 1`, `DisplayResumeErrCount = 0`, `DisplayResumeSpiReinitCount` (0 if SPI stayed alive, >0 if SE4/GPI recovered automatically), `FrameBaseReady = 1`.
2. **Anti-jitter registry parameters (defaults unchanged from `0.30.0.0`)**:
   - `FrameLiftFrames` (default `10`, min `1`)
   - `FrameHoldDeadbandPx` (default `20`, `0` disables deadband)
   - `FrameSmoothSlowPx` (default `30`), `FrameSmoothMedPx` (default `80`)
   - `FrameSmoothAlphaSlow` (default `1`, `1..8`), `FrameSmoothAlphaMed` (default `3`, `1..8`), `FrameSmoothAlphaFast` (default `6`, `1..8`)
   - Verify `EffectiveFrame*` DWORDs match.

---

## Rollback

```powershell
$p = "HKLM:\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters"
Set-ItemProperty $p -Name Arm -Type DWord -Value 0
$dev = Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\NXTOUCH*" -or $_.InstanceId -like "ACPI\NXTS0001*" }
if ($dev) { Disable-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false }
```
