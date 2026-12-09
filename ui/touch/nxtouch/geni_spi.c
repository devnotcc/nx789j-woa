#include "nxtouch.h"
#include <ntstrsafe.h>

static ULONG Rd32(volatile UCHAR *base, ULONG off)
{
    return *(volatile ULONG *)(base + off);
}

static VOID Wr32(volatile UCHAR *base, ULONG off, ULONG val)
{
    *(volatile ULONG *)(base + off) = val;
    KeMemoryBarrier();
}

static VOID StallMs(ULONG ms)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)ms * 10000LL;
    (void)KeDelayExecutionThread(KernelMode, FALSE, &d);
}

VOID GeniProbeReadOnly(NXTOUCH_DEV *d)
{
    static const PCWSTR gpioNames[6] = { L"48", L"49", L"50", L"51", L"161", L"162" };
    volatile UCHAR *gpios[6] = { d->GpioSpi[0], d->GpioSpi[1], d->GpioSpi[2], d->GpioSpi[3], d->GpioRst, d->GpioIrq };
    ULONG vote1, s4cbcr, mahb, sahb, core, core2x;

    NtFlushBreadcrumb(L"probe-gcc");
    vote1 = Rd32(d->Gcc, GCC_APCS_VOTE1);
    s4cbcr = Rd32(d->Gcc, GCC_QUP1_S4_CBCR);
    mahb = Rd32(d->Gcc, GCC_QUP1_M_AHB_CBCR);
    sahb = Rd32(d->Gcc, GCC_QUP1_S_AHB_CBCR);
    core = Rd32(d->Gcc, GCC_QUP1_CORE_CBCR);
    core2x = Rd32(d->Gcc, GCC_QUP1_CORE2X_CBCR);

    NtRegDword(L"ProbeVote1", vote1);
    NtRegDword(L"ProbeS4Cbcr", s4cbcr);
    NtRegDword(L"ProbeS4Cmd", Rd32(d->Gcc, GCC_QUP1_S4_CMD));
    NtRegDword(L"ProbeS4Cfg", Rd32(d->Gcc, GCC_QUP1_S4_CFG));
    NtRegDword(L"ProbeMahbCbcr", mahb);
    NtRegDword(L"ProbeSahbCbcr", sahb);
    NtRegDword(L"ProbeCoreCbcr", core);
    NtRegDword(L"ProbeCore2xCbcr", core2x);

    NtFlushBreadcrumb(L"probe-tlmm");
    for (ULONG i = 0; i < 6; i++) {
        WCHAR kCfg[32], kIo[32];
        RtlStringCchPrintfW(kCfg, 32, L"ProbeGpio%lsCfg", gpioNames[i]);
        RtlStringCchPrintfW(kIo, 32, L"ProbeGpio%lsIo", gpioNames[i]);
        NtRegDword(kCfg, Rd32(gpios[i], TLMM_CFG));
        NtRegDword(kIo, Rd32(gpios[i], TLMM_IN_OUT));
    }

    // Only read SE4 if M_AHB & S4 clocks are already on (CLK_OFF bit 31 == 0)
    if (!(mahb & 0x80000000UL) && !(s4cbcr & 0x80000000UL)) {
        ULONG fw;
        NtFlushBreadcrumb(L"probe-se4");
        fw = Rd32(d->Se, GENI_FW_REVISION_RO);
        NtRegDword(L"ProbeFwRev", fw);
        NtRegDword(L"ProbeProtocol", (fw >> 8) & 0xFF);
        NtRegDword(L"ProbeSeStatus", Rd32(d->Se, SE_GENI_STATUS));
        NtRegDword(L"ProbeSerClk", Rd32(d->Se, GENI_SER_M_CLK_CFG));
        NtRegDword(L"ProbeHwParam0", Rd32(d->Se, SE_HW_PARAM_0));
        NtRegDword(L"ProbeHwParam1", Rd32(d->Se, SE_HW_PARAM_1));
        NtRegDword(L"ProbeIos", Rd32(d->Se, SE_GENI_IOS));
        NtRegDword(L"ProbeIfDisableRo", Rd32(d->Se, GENI_IF_DISABLE_RO));
        NtRegDword(L"ProbeClkCtrlRo", Rd32(d->Se, GENI_CLK_CTRL_RO));
        NtRegDword(L"ProbeDmaModeEn", Rd32(d->Se, SE_GENI_DMA_MODE_EN));
        NtRegDword(L"ProbeGsiEventEn", Rd32(d->Se, SE_GSI_EVENT_EN));
        NtRegDword(L"ProbeIrqEn", Rd32(d->Se, SE_IRQ_EN));
        NtRegDword(L"ProbeMCmd0", Rd32(d->Se, SE_GENI_M_CMD0));
        NtRegDword(L"ProbeSeClocked", 1);
    } else {
        NtRegDword(L"ProbeSeClocked", 0);
    }
}

NTSTATUS GeniScanTlmmIrqsReadOnly(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *tlmm;
    ULONG enabledCount = 0, pendingCount = 0, apssEnabledCount = 0, logged = 0;
    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"tlmm-irq-scan");
    pa.QuadPart = 0x0F100000ULL;
    tlmm = (volatile UCHAR *)MmMapIoSpaceEx(pa, 210UL * 0x1000UL, PAGE_READONLY);
    if (!tlmm) return STATUS_INSUFFICIENT_RESOURCES;

    for (ULONG n = 0; n < 210UL; n++) {
        ULONG cfg, st, tgt;
        if (n == 40 || n == 41 || n == 42 || n == 43 || n == 74) continue; // qcom,gpios-reserved
        cfg = Rd32(tlmm + (n * 0x1000UL), TLMM_INTR_CFG);
        st  = Rd32(tlmm + (n * 0x1000UL), TLMM_INTR_STATUS);
        tgt = (cfg >> 8) & 7UL; // SM8750 intr_target_bit = 8
        if (n == 162UL) {
            NtRegDword(L"TlmmGpio162IntrCfg", cfg);
            NtRegDword(L"TlmmGpio162IntrStat", st);
        }
        if (cfg & 1UL) {
            enabledCount++;
            if (tgt == 3UL) apssEnabledCount++;
        }
        if (st & 1UL) pendingCount++;
        if (((cfg & 1UL) || (st & 1UL)) && logged < 16UL) {
            WCHAR k[24], v[64];
            RtlStringCchPrintfW(k, 24, L"TlmmIrq%u", logged);
            RtlStringCchPrintfW(v, 64, L"gpio%u cfg=0x%08X st=0x%X tgt=%u", n, cfg, st, tgt);
            NtRegStr(k, v);
            logged++;
        }
    }

    MmUnmapIoSpace((PVOID)tlmm, 210UL * 0x1000UL);
    NtRegDword(L"TlmmIrqEnabledCount", enabledCount);
    NtRegDword(L"TlmmIrqPendingCount", pendingCount);
    NtRegDword(L"TlmmIrqApssEnabledCount", apssEnabledCount);
    NtRegDword(L"TlmmIrqLoggedCount", logged);
    return STATUS_SUCCESS;
}

static NTSTATUS EnableQupClocks(NXTOUCH_DEV *d)
{
    ULONG mask = GCC_VOTE_CORE2X | GCC_VOTE_CORE | GCC_VOTE_M_AHB | GCC_VOTE_S_AHB | GCC_VOTE_S4;
    ULONG v = Rd32(d->Gcc, GCC_APCS_VOTE1);
    ULONG i;

    NtFlushBreadcrumb(L"clk-vote");
    Wr32(d->Gcc, GCC_APCS_VOTE1, v | mask);
    for (i = 0; i < 200; i++) {
        if (!(Rd32(d->Gcc, GCC_QUP1_S4_CBCR) & 0x80000000UL) &&
            !(Rd32(d->Gcc, GCC_QUP1_M_AHB_CBCR) & 0x80000000UL) &&
            !(Rd32(d->Gcc, GCC_QUP1_S_AHB_CBCR) & 0x80000000UL) &&
            !(Rd32(d->Gcc, GCC_QUP1_CORE_CBCR) & 0x80000000UL)) {
            return STATUS_SUCCESS;
        }
        KeStallExecutionProcessor(50);
    }
    NtRegDword(L"ClkTimeoutS4", Rd32(d->Gcc, GCC_QUP1_S4_CBCR));
    NtRegDword(L"ClkTimeoutMahb", Rd32(d->Gcc, GCC_QUP1_M_AHB_CBCR));
    return STATUS_IO_TIMEOUT;
}

static VOID ConfigPins(NXTOUCH_DEV *d)
{
    static const PCWSTR names[6] = { L"48", L"49", L"50", L"51", L"161", L"162" };
    volatile UCHAR *gpios[6] = { d->GpioSpi[0], d->GpioSpi[1], d->GpioSpi[2], d->GpioSpi[3], d->GpioRst, d->GpioIrq };

    NtFlushBreadcrumb(L"tlmm-cfg");
    // Upstream pinctrl-sm8750.c: PINGROUP(48..51, qup1_se4, ...), qup1_se4 = funcsel 1 (bits[5:2] = 1<<2 = 0x4)
    Wr32(d->GpioSpi[0], TLMM_CFG, (1UL << 2) | (2UL << 6) | 3UL);
    Wr32(d->GpioSpi[1], TLMM_CFG, (1UL << 2) | (2UL << 6) | 0UL);
    Wr32(d->GpioSpi[2], TLMM_CFG, (1UL << 2) | (2UL << 6) | 0UL);
    Wr32(d->GpioSpi[3], TLMM_CFG, (1UL << 2) | (2UL << 6) | 0UL);

    // GPIO 161: Reset output (OE=bit9, func=0), initially high (OUT=bit1)
    Wr32(d->GpioRst, TLMM_IN_OUT, (1UL << 1));
    Wr32(d->GpioRst, TLMM_CFG, (1UL << 9) | (0UL << 6) | 0UL);

    // GPIO 162: IRQ input (OE=0, pull-up=3, func=0)
    Wr32(d->GpioIrq, TLMM_CFG, 3UL);

    for (ULONG i = 0; i < 6; i++) {
        WCHAR k[32];
        RtlStringCchPrintfW(k, 32, L"InitGpio%lsCfg", names[i]);
        NtRegDword(k, Rd32(gpios[i], TLMM_CFG));
    }
}

static VOID ConfigPacking(volatile UCHAR *se)
{
    // 8-bit words, 4 words per FIFO entry, MSB-to-LSB on wire
    ULONG cfg[4] = {0};
    ULONG idx = 7;
    for (ULONG i = 0; i < 4; i++) {
        cfg[i] = (idx << 5) | (1UL << 4) | (7UL << 1);
        idx += 8;
    }
    cfg[3] |= 1UL; // PACKING_STOP_BIT
    Wr32(se, SE_GENI_TX_PACK0, cfg[0] | (cfg[1] << 10));
    Wr32(se, SE_GENI_TX_PACK1, cfg[2] | (cfg[3] << 10));
    Wr32(se, SE_GENI_RX_PACK0, cfg[0] | (cfg[1] << 10));
    Wr32(se, SE_GENI_RX_PACK1, cfg[2] | (cfg[3] << 10));
    Wr32(se, 0x254UL, 0); // SE_GENI_BYTE_GRAN: 4x8
}

NTSTATUS GeniSpiInit(NXTOUCH_DEV *d)
{
    NTSTATUS st = EnableQupClocks(d);
    ULONG fw, proto, clkCfg, p0, p1;
    if (!NT_SUCCESS(st)) return st;

    ConfigPins(d);

    NtFlushBreadcrumb(L"geni-init");
    fw = Rd32(d->Se, GENI_FW_REVISION_RO);
    proto = (fw >> 8) & 0xFF;
    NtRegDword(L"InitFwRev", fw);
    NtRegDword(L"InitProtocol", proto);
    if (proto != 1) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    // Pre-init snapshot (before any writes to SE4)
    {
        ULONG ifDis = Rd32(d->Se, GENI_IF_DISABLE_RO);
        NtRegDword(L"PreIfDisableRo", ifDis);
        NtRegDword(L"PreFifoIfDisable", ifDis & 1UL);
        NtRegDword(L"PreClkCtrlRo", Rd32(d->Se, GENI_CLK_CTRL_RO));
        NtRegDword(L"PreDmaModeEn", Rd32(d->Se, SE_GENI_DMA_MODE_EN));
        NtRegDword(L"PreGsiEventEn", Rd32(d->Se, SE_GSI_EVENT_EN));
        NtRegDword(L"PreIrqEn", Rd32(d->Se, SE_IRQ_EN));
        NtRegDword(L"PreMIrqEn", Rd32(d->Se, SE_GENI_M_IRQ_EN));
        NtRegDword(L"PreMIrqStat", Rd32(d->Se, SE_GENI_M_IRQ_STATUS));
        NtRegDword(L"PreGeniStat", Rd32(d->Se, SE_GENI_STATUS));
        NtRegDword(L"PreMCmd0", Rd32(d->Se, SE_GENI_M_CMD0));
        NtRegDword(L"PreIos", Rd32(d->Se, SE_GENI_IOS));
    }

    // Read FIFO depths from HW_PARAM_0/1 (default 16 words if 0)
    p0 = Rd32(d->Se, SE_HW_PARAM_0);
    p1 = Rd32(d->Se, SE_HW_PARAM_1);
    d->TxFifoDepth = (p0 >> 16) & 0x3FUL;
    d->RxFifoDepth = (p1 >> 16) & 0x3FUL;
    if (!d->TxFifoDepth) d->TxFifoDepth = 16;
    if (!d->RxFifoDepth) d->RxFifoDepth = 16;
    NtRegDword(L"InitTxFifoDepth", d->TxFifoDepth);
    NtRegDword(L"InitRxFifoDepth", d->RxFifoDepth);

    // geni_se_io_init + geni_se_io_set_mode
    Wr32(d->Se, SE_GENI_CGC_CTRL, Rd32(d->Se, SE_GENI_CGC_CTRL) | 0x7FUL);
    Wr32(d->Se, SE_DMA_GENERAL_CFG, Rd32(d->Se, SE_DMA_GENERAL_CFG) | 0x0FUL);
    Wr32(d->Se, GENI_OUTPUT_CTRL, 0x7FUL);
    Wr32(d->Se, GENI_FORCE_DEFAULT, 1UL);
    NtRegDword(L"PostForceDefStat", Rd32(d->Se, SE_GENI_STATUS));

    if (Rd32(d->Se, GENI_IF_DISABLE_RO) & 1UL) {
        ULONG mIrqEn;
        // geni_se_select_mode(GENI_GPI_DMA)
        Wr32(d->Se, SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFUL);
        Wr32(d->Se, SE_GENI_S_IRQ_CLEAR, 0xFFFFFFFFUL);
        Wr32(d->Se, SE_IRQ_EN, 0);
        mIrqEn = Rd32(d->Se, SE_GENI_M_IRQ_EN);
        mIrqEn &= ~(M_CMD_DONE | M_TX_FIFO_WATERMARK | M_RX_FIFO_WATERMARK | M_RX_FIFO_LAST);
        Wr32(d->Se, SE_GENI_M_IRQ_EN, mIrqEn);
        Wr32(d->Se, SE_GENI_DMA_MODE_EN, 1UL);
        Wr32(d->Se, SE_GSI_EVENT_EN, Rd32(d->Se, SE_GSI_EVENT_EN) | 0xFUL);
        Wr32(d->Se, SE_GENI_RX_WM, d->RxFifoDepth > 3 ? d->RxFifoDepth - 3 : 1);
        Wr32(d->Se, SE_GENI_RX_RFR_WM, d->RxFifoDepth > 2 ? d->RxFifoDepth - 2 : 1);
        Wr32(d->Se, SE_SPI_TRANS_CFG, Rd32(d->Se, SE_SPI_TRANS_CFG) & ~1UL);
        st = GpiDmaInit(d);
        if (NT_SUCCESS(st)) d->UseGpi = TRUE;
    } else {
        d->UseGpi = FALSE;
        Wr32(d->Se, SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFUL);
        Wr32(d->Se, SE_GSI_EVENT_EN, 0);
        Wr32(d->Se, SE_IRQ_EN, 0xFUL);
        Wr32(d->Se, SE_GENI_DMA_MODE_EN, 0);
        Wr32(d->Se, SE_GENI_M_IRQ_EN,
             M_CMD_DONE | M_CMD_OVERRUN | M_CMD_FAILURE | M_CMD_CANCEL | M_CMD_ABORT |
             M_RX_FIFO_WATERMARK | M_RX_FIFO_LAST | M_TX_FIFO_WATERMARK);
        Wr32(d->Se, SE_GENI_CLK_SEL, 0);

        clkCfg = Rd32(d->Se, GENI_SER_M_CLK_CFG);
        if (!(clkCfg & 1UL)) {
            // Enable serial clock divider (div = 2 -> ~9.6 MHz on 19.2 MHz XO)
            Wr32(d->Se, GENI_SER_M_CLK_CFG, 1UL | (2UL << 4));
        }
        NtRegDword(L"InitSerClk", Rd32(d->Se, GENI_SER_M_CLK_CFG));

        Wr32(d->Se, SE_SPI_LOOPBACK, 0);
        Wr32(d->Se, SE_SPI_DEMUX_SEL, 0);
        Wr32(d->Se, SE_SPI_DEMUX_OUT_INV, 0);
        Wr32(d->Se, SE_SPI_CPHA, 0);
        Wr32(d->Se, SE_SPI_CPOL, 0);
        Wr32(d->Se, SE_SPI_TRANS_CFG, 0);
        Wr32(d->Se, SE_SPI_WORD_LEN, 4); // 8 - 4
        ConfigPacking(d->Se);
        Wr32(d->Se, SE_GENI_TX_WM, 0);
        Wr32(d->Se, SE_GENI_RX_WM, 1);
        Wr32(d->Se, SE_GENI_RX_RFR_WM, d->RxFifoDepth > 2 ? d->RxFifoDepth - 2 : 1);
        st = STATUS_SUCCESS;
    }

    // Post-init snapshot
    NtRegDword(L"PostIfDisableRo", Rd32(d->Se, GENI_IF_DISABLE_RO));
    NtRegDword(L"PostClkCtrlRo", Rd32(d->Se, GENI_CLK_CTRL_RO));
    NtRegDword(L"PostDmaModeEn", Rd32(d->Se, SE_GENI_DMA_MODE_EN));
    NtRegDword(L"PostGsiEventEn", Rd32(d->Se, SE_GSI_EVENT_EN));
    NtRegDword(L"PostIrqEn", Rd32(d->Se, SE_IRQ_EN));
    NtRegDword(L"PostMIrqEn", Rd32(d->Se, SE_GENI_M_IRQ_EN));
    NtRegDword(L"PostMIrqStat", Rd32(d->Se, SE_GENI_M_IRQ_STATUS));
    NtRegDword(L"PostGeniStat", Rd32(d->Se, SE_GENI_STATUS));
    NtRegDword(L"PostMCmd0", Rd32(d->Se, SE_GENI_M_CMD0));
    NtRegDword(L"PostIos", Rd32(d->Se, SE_GENI_IOS));
    return st;
}

VOID GeniSpiDeinit(NXTOUCH_DEV *d)
{
    if (d->UseGpi) {
        GpiDmaDeinit(d);
        d->UseGpi = FALSE;
    }
}

VOID GoodixAssertResetLow(NXTOUCH_DEV *d)
{
    Wr32(d->GpioRst, TLMM_IN_OUT, 0);
}

VOID GoodixReleaseResetHigh(NXTOUCH_DEV *d)
{
    Wr32(d->GpioRst, TLMM_IN_OUT, (1UL << 1));
    StallMs(100);
}

VOID GoodixHwReset(NXTOUCH_DEV *d)
{
    GoodixAssertResetLow(d);
    StallMs(5);
    GoodixReleaseResetHigh(d);
}

BOOLEAN GoodixIrqAsserted(NXTOUCH_DEV *d)
{
    return (Rd32(d->GpioIrq, TLMM_IN_OUT) & 1UL) == 0;
}

VOID GoodixEnableTlmmIrq(NXTOUCH_DEV *d, BOOLEAN Enable)
{
    ULONG cfg;
    if (!d->GpioIrq) return;
    if (Enable) {
        Wr32(d->GpioIrq, TLMM_INTR_STATUS, 0);
        // Upstream drivers/pinctrl/qcom/pinctrl-sm8750.c + pinctrl-msm.c:
        // bit 0: INTR_ENABLE, bit 1: POLARITY (1 for EDGE_FALLING, 0 for LEVEL_LOW),
        // bits[3:2]: DETECTION (2=EDGE_FALLING, 0=LEVEL), bit 4: RAW_STATUS_EN,
        // bit 6: WAKEUP_PRESENT(RO), bit 7: WAKEUP_ENABLE (0=summary GSIV 0xF0),
        // bits[10:8]: TARGET (3=APSS/KPSS -> 0x300)
        cfg = Rd32(d->GpioIrq, TLMM_INTR_CFG);
        cfg &= ~((7UL << 8) | (1UL << 7) | (1UL << 4) | (3UL << 2) | (1UL << 1) | 1UL);
        cfg |= (3UL << 8) | (1UL << 4) | 1UL;
        if (d->IrqTrigger != 1UL) {
            cfg |= (2UL << 2) | (1UL << 1); // IRQ_TYPE_EDGE_FALLING
        }
        Wr32(d->GpioIrq, TLMM_INTR_CFG, cfg);
        NtRegDword(L"Tlmm162IntrCfgPost", Rd32(d->GpioIrq, TLMM_INTR_CFG));
        NtRegDword(L"Tlmm162IntrStatPost", Rd32(d->GpioIrq, TLMM_INTR_STATUS));
    } else {
        Wr32(d->GpioIrq, TLMM_INTR_CFG, (7UL << 8));
        Wr32(d->GpioIrq, TLMM_INTR_STATUS, 0);
    }
}

static VOID LogSpiFail(NXTOUCH_DEV *d, ULONG reason, ULONG cmd, ULONG txIdx, ULONG rxIdx, ULONG len)
{
    if (d->SpiErrCount > 0) return; // keep first failure snapshot
    NtRegDword(L"SpiFailReason", reason);
    NtRegDword(L"SpiFailMIrq", Rd32(d->Se, SE_GENI_M_IRQ_STATUS));
    NtRegDword(L"SpiFailSIrq", Rd32(d->Se, SE_GENI_S_IRQ_STATUS));
    NtRegDword(L"SpiFailGeniStat", Rd32(d->Se, SE_GENI_STATUS));
    NtRegDword(L"SpiFailMCmd", cmd);
    NtRegDword(L"SpiFailMCmdReadback", Rd32(d->Se, SE_GENI_M_CMD0));
    NtRegDword(L"SpiFailIfDisable", Rd32(d->Se, GENI_IF_DISABLE_RO));
    NtRegDword(L"SpiFailDmaMode", Rd32(d->Se, SE_GENI_DMA_MODE_EN));
    NtRegDword(L"SpiFailMIrqEn", Rd32(d->Se, SE_GENI_M_IRQ_EN));
    NtRegDword(L"SpiFailIrqEn", Rd32(d->Se, SE_IRQ_EN));
    NtRegDword(L"SpiFailGsiEventEn", Rd32(d->Se, SE_GSI_EVENT_EN));
    NtRegDword(L"SpiFailSerClk", Rd32(d->Se, GENI_SER_M_CLK_CFG));
    NtRegDword(L"SpiFailTxFifo", Rd32(d->Se, SE_GENI_TX_FIFO_STAT));
    NtRegDword(L"SpiFailRxFifo", Rd32(d->Se, SE_GENI_RX_FIFO_STAT));
    NtRegDword(L"SpiFailTxIdx", txIdx);
    NtRegDword(L"SpiFailRxIdx", rxIdx);
    NtRegDword(L"SpiFailLen", len);
}

static VOID GeniSpiCancelAbort(NXTOUCH_DEV *d)
{
    ULONG i;
    Wr32(d->Se, SE_GENI_TX_WM, 0);
    Wr32(d->Se, SE_GENI_M_CMD_CTRL, 1UL << 2); // M_GENI_CMD_CANCEL
    for (i = 0; i < 500; i++) {
        ULONG irq = Rd32(d->Se, SE_GENI_M_IRQ_STATUS);
        if (irq & M_CMD_CANCEL) {
            Wr32(d->Se, SE_GENI_M_IRQ_CLEAR, irq);
            return;
        }
        KeStallExecutionProcessor(10);
    }
    Wr32(d->Se, SE_GENI_M_CMD_CTRL, 1UL << 1); // M_GENI_CMD_ABORT
    for (i = 0; i < 500; i++) {
        ULONG irq = Rd32(d->Se, SE_GENI_M_IRQ_STATUS);
        if (irq & M_CMD_ABORT) {
            Wr32(d->Se, SE_GENI_M_IRQ_CLEAR, irq);
            return;
        }
        KeStallExecutionProcessor(10);
    }
    Wr32(d->Se, SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFUL);
}

static BOOLEAN HandleTx(NXTOUCH_DEV *d, const UCHAR *Tx, ULONG *TxIdx, ULONG Len, ULONG TxWm)
{
    ULONG depth = d->TxFifoDepth ? d->TxFifoDepth : 16;
    ULONG maxBytes = (depth > TxWm ? depth - TxWm : 1) * 4;
    ULONG rem = Len - *TxIdx;
    ULONG chunk = min(rem, maxBytes);
    ULONG i = 0;

    while (i < chunk) {
        ULONG w = 0, n = min(4UL, chunk - i);
        RtlCopyMemory(&w, Tx + *TxIdx + i, n);
        *(volatile ULONG *)(d->Se + SE_GENI_TX_FIFO0) = w;
        i += n;
    }
    KeMemoryBarrier();
    *TxIdx += chunk;
    if (*TxIdx >= Len) {
        Wr32(d->Se, SE_GENI_TX_WM, 0);
        return FALSE;
    }
    return TRUE;
}

static VOID HandleRx(NXTOUCH_DEV *d, UCHAR *Rx, ULONG *RxIdx, ULONG Len)
{
    ULONG stat = Rd32(d->Se, SE_GENI_RX_FIFO_STAT);
    ULONG wc = stat & 0x01FFFFFFUL;
    ULONG rxBytes = wc * 4;
    ULONG rem = Len - *RxIdx;
    ULONG i = 0;

    if (!wc) return;
    if (stat & RX_LAST) {
        ULONG valid = (stat & RX_LAST_BYTE_VALID_MSK) >> RX_LAST_BYTE_VALID_SHFT;
        if (valid && valid < 4) rxBytes -= (4 - valid);
    }
    if (rxBytes > rem) rxBytes = rem;
    while (i < rxBytes) {
        ULONG w = *(volatile ULONG *)(d->Se + SE_GENI_RX_FIFO0);
        ULONG n = min(4UL, rxBytes - i);
        RtlCopyMemory(Rx + *RxIdx + i, &w, n);
        i += n;
    }
    *RxIdx += rxBytes;
}

NTSTATUS GeniSpiTransfer(NXTOUCH_DEV *d, const UCHAR *Tx, UCHAR *Rx, ULONG Len)
{
    ULONG txIdx = 0, rxIdx = 0, i;
    ULONG cmd = Rx ? SPI_FULL_DUPLEX : SPI_TX_ONLY;
    const ULONG txWm = 1;

    if (d->UseGpi) return GpiDmaSpiTransfer(d, Tx, Rx, Len);
    if (!Len || Len > 2048 || !Tx) return STATUS_INVALID_PARAMETER;

    for (i = 0; i < 10000 && (Rd32(d->Se, SE_GENI_STATUS) & 1UL); i++)
        KeStallExecutionProcessor(1);
    if (Rd32(d->Se, SE_GENI_STATUS) & 1UL) {
        LogSpiFail(d, 1, cmd, 0, 0, Len);
        d->SpiErrCount++;
        return STATUS_DEVICE_BUSY;
    }

    Wr32(d->Se, SE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFUL);
    Wr32(d->Se, SE_SPI_TRANS_CFG, 0);
    Wr32(d->Se, SE_SPI_TX_TRANS_LEN, Len);
    if (Rx) Wr32(d->Se, SE_SPI_RX_TRANS_LEN, Len);
    Wr32(d->Se, SE_GENI_M_CMD0, cmd);

    if (HandleTx(d, Tx, &txIdx, Len, txWm))
        Wr32(d->Se, SE_GENI_TX_WM, txWm);

    for (i = 0; i < 200000; i++) {
        ULONG irq = Rd32(d->Se, SE_GENI_M_IRQ_STATUS);
        if (irq) Wr32(d->Se, SE_GENI_M_IRQ_CLEAR, irq);

        if (irq & (M_CMD_FAILURE | M_CMD_OVERRUN | M_CMD_ABORT)) {
            LogSpiFail(d, 2, cmd, txIdx, rxIdx, Len);
            GeniSpiCancelAbort(d);
            d->SpiErrCount++;
            return STATUS_IO_DEVICE_ERROR;
        }
        if ((irq & M_TX_FIFO_WATERMARK) && txIdx < Len)
            (void)HandleTx(d, Tx, &txIdx, Len, txWm);

        if (Rx && (irq & (M_RX_FIFO_WATERMARK | M_RX_FIFO_LAST | M_CMD_DONE)) && rxIdx < Len)
            HandleRx(d, Rx, &rxIdx, Len);

        if (irq & M_CMD_DONE) {
            if (Rx && rxIdx < Len) HandleRx(d, Rx, &rxIdx, Len);
            Wr32(d->Se, SE_GENI_TX_WM, 0);
            d->SpiTxCount++;
            if (Rx) d->SpiRxCount++;
            return STATUS_SUCCESS;
        }
        KeStallExecutionProcessor(1);
    }

    LogSpiFail(d, 3, cmd, txIdx, rxIdx, Len);
    GeniSpiCancelAbort(d);
    d->SpiErrCount++;
    return STATUS_IO_TIMEOUT;
}
