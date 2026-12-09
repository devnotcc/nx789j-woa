#include "nxtouch.h"
#include <ntstrsafe.h>

// gpi_dma1 from live.dts: reg = <0xa00000 0x60000>, qcom,gpi-ee-offset = <0x10000>, qcom,gpii-mask = <0x1e>
// dmas = <&gpi_dma1 0 4 1 0x40 2 &gpi_dma1 1 4 1 0x40 2> -> seid = 4, protocol = 1 (SPI)
#define GPI_DMA1_PA            0x00A00000ULL
#define GPI_EE_OFFSET          0x10000ULL
#define GPI_GPII_STRIDE        0x4000ULL
#define GPI_GPII_SIZE          0x4000UL
#define GPI_GPII_MASK          0x1EUL // GPII 1..4 (never touch GPII 0 / static-gpii-mask=1)
#define GPI_GPII_PA(n)         (GPI_DMA1_PA + GPI_EE_OFFSET + (GPI_GPII_STRIDE * (ULONGLONG)(n)))

#define GPI_SEID               4UL
#define GPI_PROTO_SPI          1UL

// Relative offsets inside a single GPII 0x4000-byte window
#define GPII_CH_CNTXT(k, off)  (0x0000UL + (0x80UL * (k)) + (off))
#define GPII_CH_QOS(k)         (0x005CUL + (0x80UL * (k)))
#define GPII_CH_SCRATCH_0(k)   (0x0060UL + (0x80UL * (k)))
#define GPII_CH_SCRATCH_1(k)   (0x0064UL + (0x80UL * (k)))
#define GPII_CH_SCRATCH_2(k)   (0x0068UL + (0x80UL * (k)))
#define GPII_CH_SCRATCH_3(k)   (0x006CUL + (0x80UL * (k)))
#define GPII_EV_CNTXT(off)     (0x1000UL + (off))
#define GPII_CH_DB_LSB(k)      (0x2000UL + (8UL * (k)))
#define GPII_CH_DB_MSB(k)      (0x2004UL + (8UL * (k)))
#define GPII_EV_DB_LSB         0x2100UL
#define GPII_EV_DB_MSB         0x2104UL
#define GPII_CH_CMD            0x3008UL
#define GPII_EV_CMD            0x3010UL
#define GPII_TYPE_IRQ          0x3080UL
#define GPII_TYPE_IRQ_MSK      0x3088UL
#define GPII_SRC_CH_IRQ        0x3090UL
#define GPII_SRC_EV_IRQ        0x3094UL
#define GPII_SRC_CH_IRQ_MSK    0x3098UL
#define GPII_SRC_EV_IRQ_MSK    0x309CUL
#define GPII_SRC_CH_IRQ_CLR    0x30A0UL
#define GPII_SRC_EV_IRQ_CLR    0x30A4UL
#define GPII_SRC_IEOB_IRQ_MSK  0x30B8UL
#define GPII_SRC_IEOB_IRQ_CLR  0x30C0UL
#define GPII_GLOB_IRQ_STTS     0x3100UL
#define GPII_GLOB_IRQ_EN       0x3108UL
#define GPII_GLOB_IRQ_CLR      0x3110UL
#define GPII_GPII_IRQ_STTS     0x3118UL
#define GPII_GPII_IRQ_EN       0x3120UL
#define GPII_GPII_IRQ_CLR      0x3128UL
#define GPII_INTSET            0x3180UL
#define GPII_MSI_BASE_LSB      0x3188UL
#define GPII_MSI_BASE_MSB      0x318CUL
#define GPII_ERROR_LOG         0x3200UL
#define GPII_SCRATCH_0         0x3400UL
#define GPII_SCRATCH_1         0x3404UL

#define CNTXT_0_CONFIG         0x00UL
#define CNTXT_1_R_LENGTH       0x04UL
#define CNTXT_2_RING_BASE_LSB  0x08UL
#define CNTXT_3_RING_BASE_MSB  0x0CUL
#define CNTXT_4_RING_RP_LSB    0x10UL
#define CNTXT_8_RING_INT_MOD   0x20UL
#define CNTXT_10_RING_MSI_LSB  0x28UL
#define CNTXT_11_RING_MSI_MSB  0x2CUL
#define CNTXT_12_RING_RP_UPD_L 0x30UL
#define CNTXT_13_RING_RP_UPD_H 0x34UL

#define CH_CMD_ALLOC           0UL
#define CH_CMD_START           1UL
#define CH_CMD_STOP            2UL
#define CH_CMD_RESET           9UL
#define CH_CMD_DEALLOC         10UL

#define EV_CMD_ALLOC           0UL
#define EV_CMD_DEALLOC         10UL

#define EV_STATE_NOT_ALLOC     0UL
#define EV_STATE_ALLOCATED     1UL

#define CH_STATE_NOT_ALLOC     0UL
#define CH_STATE_ALLOCATED     1UL
#define CH_STATE_STARTED       2UL
#define CH_STATE_STOPPED       3UL

#define TRE_TYPE_DMA           0x10UL
#define TRE_TYPE_GO            0x20UL
#define TRE_TYPE_CONFIG0       0x22UL

#define TRE_FLAGS_CHAIN        (1UL << 0)
#define TRE_FLAGS_IEOB         (1UL << 8)
#define TRE_FLAGS_IEOT         (1UL << 9)
#define TRE_FLAGS_LINK         (1UL << 11)

#define EV_TYPE_XFER_COMPL     0x22UL
#define EV_TYPE_IMMED_DATA     0x30UL
#define EV_TYPE_QUP_NOTIF      0x31UL
#define TCE_UNEXP_ERR          16UL

// 16 KB contiguous non-cached DMA layout:
// +0x0000: EV ring (128 * 16 = 2048 B, 4K aligned)
// +0x1000: TX ring ( 64 * 16 = 1024 B, 4K aligned)
// +0x1800: RX ring ( 64 * 16 = 1024 B, 2K aligned)
// +0x2000: TX bounce buffer (4096 B)
// +0x3000: RX bounce buffer (4096 B)
#define GPI_DMA_MEM_SIZE       0x4000UL
#define GPI_EV_RING_OFF        0x0000UL
#define GPI_EV_RING_LEN        2048UL
#define GPI_TX_RING_OFF        0x1000UL
#define GPI_RX_RING_OFF        0x1800UL
#define GPI_CH_RING_LEN        1024UL
#define GPI_TX_BUF_OFF         0x2000UL
#define GPI_RX_BUF_OFF         0x3000UL
#define GPI_TRE_SIZE           16UL

typedef struct _GPI_TRE {
    ULONG dw[4];
} GPI_TRE;

static ULONG Rd32(volatile UCHAR *base, ULONG off)
{
    return *(volatile ULONG *)(base + off);
}

static VOID Wr32(volatile UCHAR *base, ULONG off, ULONG val)
{
    *(volatile ULONG *)(base + off) = val;
    KeMemoryBarrier();
}

static BOOLEAN PollEvCmdState(volatile UCHAR *gpii, ULONG targetState)
{
    for (ULONG i = 0; i < 25000; i++) {
        ULONG st = (Rd32(gpii, GPII_EV_CNTXT(CNTXT_0_CONFIG)) >> 20) & 0xFUL;
        if (st == targetState) {
            ULONG clr = Rd32(gpii, GPII_SRC_EV_IRQ);
            if (clr) Wr32(gpii, GPII_SRC_EV_IRQ_CLR, clr);
            return TRUE;
        }
        KeStallExecutionProcessor(10);
    }
    return FALSE;
}

static BOOLEAN PollChCmdState(volatile UCHAR *gpii, ULONG chid, ULONG targetState)
{
    for (ULONG i = 0; i < 25000; i++) {
        ULONG st = (Rd32(gpii, GPII_CH_CNTXT(chid, CNTXT_0_CONFIG)) >> 20) & 0xFUL;
        if (st == targetState) {
            ULONG clr = Rd32(gpii, GPII_SRC_CH_IRQ);
            if (clr) Wr32(gpii, GPII_SRC_CH_IRQ_CLR, clr);
            return TRUE;
        }
        KeStallExecutionProcessor(10);
    }
    return FALSE;
}

static BOOLEAN SendEvCmd(volatile UCHAR *gpii, ULONG opcode, ULONG targetState)
{
    Wr32(gpii, GPII_EV_CMD, (opcode << 24) | 0UL);
    return PollEvCmdState(gpii, targetState);
}

static BOOLEAN SendChCmd(volatile UCHAR *gpii, ULONG chid, ULONG opcode, ULONG targetState)
{
    Wr32(gpii, GPII_CH_CMD, (opcode << 24) | chid);
    if (opcode == CH_CMD_DEALLOC) {
        KeStallExecutionProcessor(200);
        ULONG clr = Rd32(gpii, GPII_SRC_CH_IRQ);
        if (clr) Wr32(gpii, GPII_SRC_CH_IRQ_CLR, clr);
        return TRUE;
    }
    return PollChCmdState(gpii, chid, targetState);
}

static VOID LogGpiSnapshot(NXTOUCH_DEV *d, PCWSTR prefix)
{
    if (!d->Gpii) return;
    if (prefix[0] == L'F') {
        NtRegDword(L"GpiFailEvCntxt0", Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_0_CONFIG)));
        NtRegDword(L"GpiFailCh0Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(0, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiFailCh1Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiFailCh0Rp", Rd32(d->Gpii, GPII_CH_CNTXT(0, CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiFailCh1Rp", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiFailEvRp", Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiFailTypeIrq", Rd32(d->Gpii, GPII_TYPE_IRQ));
        NtRegDword(L"GpiFailGlobIrq", Rd32(d->Gpii, GPII_GLOB_IRQ_STTS));
        NtRegDword(L"GpiFailGpiiIrq", Rd32(d->Gpii, GPII_GPII_IRQ_STTS));
        NtRegDword(L"GpiFailErrorLog", Rd32(d->Gpii, GPII_ERROR_LOG));
        NtRegDword(L"GpiFailSeGeniStat", Rd32(d->Se, SE_GENI_STATUS));
        NtRegDword(L"GpiFailSeMIrq", Rd32(d->Se, SE_GENI_M_IRQ_STATUS));
        NtRegDword(L"GpiFailSeSIrq", Rd32(d->Se, SE_GENI_S_IRQ_STATUS));
    } else {
        NtRegDword(L"GpiEvCntxt0", Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_0_CONFIG)));
        NtRegDword(L"GpiCh0Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(0, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiCh1Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiErrorLog", Rd32(d->Gpii, GPII_ERROR_LOG));
    }
}

NTSTATUS GpiDmaInit(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS low = {0}, high = {0}, boundary = {0};
    ULONG evStates = 0, ch0States = 0, ch1States = 0;
    ULONG chosen = 0xFFFFFFFFUL;
    volatile UCHAR *chosenMap = NULL;
    ULONGLONG evPa, txPa, rxPa;

    NtFlushBreadcrumb(L"gpi-scan");
    for (ULONG n = 1; n < 5; n++) {
        PHYSICAL_ADDRESS pa;
        volatile UCHAR *m;
        ULONG evSt, c0St, c1St;
        if (!(GPI_GPII_MASK & (1UL << n))) continue;
        pa.QuadPart = (LONGLONG)GPI_GPII_PA(n);
        m = (volatile UCHAR *)MmMapIoSpace(pa, GPI_GPII_SIZE, MmNonCached);
        if (!m) continue;
        evSt = (Rd32(m, GPII_EV_CNTXT(CNTXT_0_CONFIG)) >> 20) & 0xFUL;
        c0St = (Rd32(m, GPII_CH_CNTXT(0, CNTXT_0_CONFIG)) >> 20) & 0xFUL;
        c1St = (Rd32(m, GPII_CH_CNTXT(1, CNTXT_0_CONFIG)) >> 20) & 0xFUL;
        evStates  |= (evSt & 0xFUL) << (n * 4);
        ch0States |= (c0St & 0xFUL) << (n * 4);
        ch1States |= (c1St & 0xFUL) << (n * 4);
        if (chosen == 0xFFFFFFFFUL && evSt == 0 && c0St == 0 && c1St == 0) {
            chosen = n;
            chosenMap = m;
        } else {
            MmUnmapIoSpace((PVOID)m, GPI_GPII_SIZE);
        }
    }
    NtRegDword(L"GpiScanEvStates", evStates);
    NtRegDword(L"GpiScanCh0States", ch0States);
    NtRegDword(L"GpiScanCh1States", ch1States);
    NtRegDword(L"GpiGpiiId", chosen);

    if (chosen == 0xFFFFFFFFUL || !chosenMap) {
        NtRegDword(L"GpiInitOk", 0);
        return STATUS_DEVICE_BUSY;
    }
    d->GpiiId = chosen;
    d->Gpii = chosenMap;

    high.QuadPart = 0xFFFFFFFFLL;
    d->GpiDmaMem = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(
        GPI_DMA_MEM_SIZE, low, high, boundary, MmNonCached);
    if (!d->GpiDmaMem) {
        high.QuadPart = 0xFFFFFFFFFFFFLL;
        d->GpiDmaMem = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(
            GPI_DMA_MEM_SIZE, low, high, boundary, MmNonCached);
    }
    if (!d->GpiDmaMem) {
        MmUnmapIoSpace((PVOID)d->Gpii, GPI_GPII_SIZE);
        d->Gpii = NULL;
        NtRegDword(L"GpiInitOk", 0);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(d->GpiDmaMem, GPI_DMA_MEM_SIZE);
    d->GpiDmaPa = (ULONGLONG)MmGetPhysicalAddress(d->GpiDmaMem).QuadPart;
    NtRegDword(L"GpiDmaPaLo", (ULONG)d->GpiDmaPa);
    NtRegDword(L"GpiDmaPaHi", (ULONG)(d->GpiDmaPa >> 32));

    NtFlushBreadcrumb(L"gpi-init-write");

    // Clear stale statuses; keep TYPE_IRQ_MSK = 0 (polling mode, no GIC IRQ hooked)
    Wr32(d->Gpii, GPII_TYPE_IRQ_MSK, 0);
    Wr32(d->Gpii, GPII_SRC_CH_IRQ_CLR, 0xFFFFFFFFUL);
    Wr32(d->Gpii, GPII_SRC_EV_IRQ_CLR, 0xFFFFFFFFUL);
    Wr32(d->Gpii, GPII_SRC_IEOB_IRQ_CLR, 0xFFFFFFFFUL);
    Wr32(d->Gpii, GPII_GLOB_IRQ_CLR, 0xFFFFFFFFUL);
    Wr32(d->Gpii, GPII_GPII_IRQ_CLR, 0xFFFFFFFFUL);
    Wr32(d->Gpii, GPII_ERROR_LOG, 0);

    Wr32(d->Gpii, GPII_SRC_IEOB_IRQ_MSK, 1UL);
    Wr32(d->Gpii, GPII_SRC_CH_IRQ_MSK, 3UL);
    Wr32(d->Gpii, GPII_SRC_EV_IRQ_MSK, 1UL);
    Wr32(d->Gpii, GPII_GLOB_IRQ_EN, 0xFUL);
    Wr32(d->Gpii, GPII_GPII_IRQ_EN, 0xFUL);
    Wr32(d->Gpii, GPII_MSI_BASE_LSB, 0);
    Wr32(d->Gpii, GPII_MSI_BASE_MSB, 0);
    Wr32(d->Gpii, GPII_SCRATCH_0, 0);
    Wr32(d->Gpii, GPII_SCRATCH_1, 0);
    Wr32(d->Gpii, GPII_INTSET, 1UL);

    // Allocate & configure EV0 ring
    if (!SendEvCmd(d->Gpii, EV_CMD_ALLOC, EV_STATE_ALLOCATED)) {
        NtRegDword(L"GpiInitFailStage", 1);
        LogGpiSnapshot(d, L"Fail");
        GpiDmaDeinit(d);
        return STATUS_IO_TIMEOUT;
    }

    evPa = d->GpiDmaPa + GPI_EV_RING_OFF;
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_0_CONFIG), (16UL << 24) | (1UL << 16) | 2UL);
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_1_R_LENGTH), GPI_EV_RING_LEN);
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_2_RING_BASE_LSB), (ULONG)evPa);
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_3_RING_BASE_MSB), (ULONG)(evPa >> 32));
    Wr32(d->Gpii, GPII_EV_DB_MSB, (ULONG)(evPa >> 32));
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_8_RING_INT_MOD), 0);
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_10_RING_MSI_LSB), 0);
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_11_RING_MSI_MSB), 0);
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_12_RING_RP_UPD_L), 0);
    Wr32(d->Gpii, GPII_EV_CNTXT(CNTXT_13_RING_RP_UPD_H), 0);

    d->EvRp = 0;
    d->EvWp = GPI_EV_RING_LEN - GPI_TRE_SIZE;
    KeMemoryBarrier();
    Wr32(d->Gpii, GPII_EV_DB_LSB, (ULONG)(evPa + d->EvWp));

    // Allocate & configure CH0 (TX, dir=1) and CH1 (RX, dir=0)
    txPa = d->GpiDmaPa + GPI_TX_RING_OFF;
    rxPa = d->GpiDmaPa + GPI_RX_RING_OFF;
    for (ULONG ch = 0; ch < 2; ch++) {
        ULONGLONG chPa = (ch == 0) ? txPa : rxPa;
        ULONG dir = (ch == 0) ? 1UL : 0UL; // OUT=1, IN=0
        ULONG pair = ch ? 0UL : 1UL;
        if (!SendChCmd(d->Gpii, ch, CH_CMD_ALLOC, CH_STATE_ALLOCATED)) {
            NtRegDword(L"GpiInitFailStage", 2 + ch);
            LogGpiSnapshot(d, L"Fail");
            GpiDmaDeinit(d);
            return STATUS_IO_TIMEOUT;
        }
        Wr32(d->Gpii, GPII_CH_CNTXT(ch, CNTXT_0_CONFIG),
             (16UL << 24) | (0UL << 14) | (dir << 3) | 2UL);
        Wr32(d->Gpii, GPII_CH_CNTXT(ch, CNTXT_1_R_LENGTH), GPI_CH_RING_LEN);
        Wr32(d->Gpii, GPII_CH_CNTXT(ch, CNTXT_2_RING_BASE_LSB), (ULONG)chPa);
        Wr32(d->Gpii, GPII_CH_CNTXT(ch, CNTXT_3_RING_BASE_MSB), (ULONG)(chPa >> 32));
        Wr32(d->Gpii, GPII_CH_DB_MSB(ch), (ULONG)(chPa >> 32));
        Wr32(d->Gpii, GPII_CH_SCRATCH_0(ch), (pair << 16) | (GPI_PROTO_SPI << 4) | GPI_SEID);
        Wr32(d->Gpii, GPII_CH_SCRATCH_1(ch), 0);
        Wr32(d->Gpii, GPII_CH_SCRATCH_2(ch), 0);
        Wr32(d->Gpii, GPII_CH_SCRATCH_3(ch), 0);
        Wr32(d->Gpii, GPII_CH_QOS(ch), 1UL);
    }
    d->TxWp = 0;
    d->RxWp = 0;

    // Start both channels
    for (ULONG ch = 0; ch < 2; ch++) {
        if (!SendChCmd(d->Gpii, ch, CH_CMD_START, CH_STATE_STARTED)) {
            NtRegDword(L"GpiInitFailStage", 4 + ch);
            LogGpiSnapshot(d, L"Fail");
            GpiDmaDeinit(d);
            return STATUS_IO_TIMEOUT;
        }
    }

    d->GpiActive = TRUE;
    NtRegDword(L"GpiInitOk", 1);
    LogGpiSnapshot(d, L"Ok");
    return STATUS_SUCCESS;
}

VOID GpiDmaDeinit(NXTOUCH_DEV *d)
{
    if (d->Gpii) {
        if (d->GpiActive) {
            for (ULONG ch = 0; ch < 2; ch++) {
                (void)SendChCmd(d->Gpii, ch, CH_CMD_STOP, CH_STATE_STOPPED);
                (void)SendChCmd(d->Gpii, ch, CH_CMD_RESET, CH_STATE_ALLOCATED);
                (void)SendChCmd(d->Gpii, ch, CH_CMD_DEALLOC, CH_STATE_NOT_ALLOC);
            }
            (void)SendEvCmd(d->Gpii, EV_CMD_DEALLOC, EV_STATE_NOT_ALLOC);
            d->GpiActive = FALSE;
        }
        Wr32(d->Gpii, GPII_TYPE_IRQ_MSK, 0);
        Wr32(d->Gpii, GPII_SRC_IEOB_IRQ_MSK, 0);
        Wr32(d->Gpii, GPII_SRC_CH_IRQ_MSK, 0);
        Wr32(d->Gpii, GPII_SRC_EV_IRQ_MSK, 0);
        Wr32(d->Gpii, GPII_GLOB_IRQ_EN, 0);
        Wr32(d->Gpii, GPII_GPII_IRQ_EN, 0);
        Wr32(d->Gpii, GPII_INTSET, 0);
        MmUnmapIoSpace((PVOID)d->Gpii, GPI_GPII_SIZE);
        d->Gpii = NULL;
    }
    if (d->GpiDmaMem) {
        MmFreeContiguousMemory(d->GpiDmaMem);
        d->GpiDmaMem = NULL;
        d->GpiDmaPa = 0;
    }
}

static VOID QueueTre(PUCHAR ringBase, ULONG *wp, const GPI_TRE *tre)
{
    volatile GPI_TRE *dst = (volatile GPI_TRE *)(ringBase + *wp);
    dst->dw[0] = tre->dw[0];
    dst->dw[1] = tre->dw[1];
    dst->dw[2] = tre->dw[2];
    dst->dw[3] = tre->dw[3];
    *wp = (*wp + GPI_TRE_SIZE) % GPI_CH_RING_LEN;
}

static VOID LogTreHex(PCWSTR Name, const GPI_TRE *tre)
{
    WCHAR buf[48];
    RtlStringCchPrintfW(buf, 48, L"%08X %08X %08X %08X",
                        tre->dw[0], tre->dw[1], tre->dw[2], tre->dw[3]);
    NtRegStr(Name, buf);
}

static VOID LogGpiFullDump(NXTOUCH_DEV *d, PCWSTR tag)
{
    if (d->Gpii) {
        NtRegDword(L"GpiDumpEvCntxt0", Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_0_CONFIG)));
        NtRegDword(L"GpiDumpEvRp", Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiDumpCh0Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(0, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiDumpCh0Rp", Rd32(d->Gpii, GPII_CH_CNTXT(0, CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiDumpCh1Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiDumpCh1Rp", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiDumpErrorLog", Rd32(d->Gpii, GPII_ERROR_LOG));
        NtRegDword(L"GpiDumpTypeIrq", Rd32(d->Gpii, GPII_TYPE_IRQ));
        NtRegDword(L"GpiDumpGlobIrq", Rd32(d->Gpii, GPII_GLOB_IRQ_STTS));
        NtRegDword(L"GpiDumpGpiiIrq", Rd32(d->Gpii, GPII_GPII_IRQ_STTS));
        NtRegDword(L"GpiDumpSrcChIrq", Rd32(d->Gpii, GPII_SRC_CH_IRQ));
        NtRegDword(L"GpiDumpSrcEvIrq", Rd32(d->Gpii, GPII_SRC_EV_IRQ));
    }
    if (d->Se) {
        NtRegDword(L"GpiDumpSeGeniStat", Rd32(d->Se, SE_GENI_STATUS));
        NtRegDword(L"GpiDumpSeDmaMode", Rd32(d->Se, SE_GENI_DMA_MODE_EN));
        NtRegDword(L"GpiDumpSeGsiEventEn", Rd32(d->Se, SE_GSI_EVENT_EN));
    }
    NtFlushBreadcrumb(tag);
}

NTSTATUS GpiDmaSpiTransfer(NXTOUCH_DEV *d, const UCHAR *Tx, UCHAR *Rx, ULONG Len)
{
    BOOLEAN isDuplex = (Rx != NULL);
    ULONGLONG evPa = d->GpiDmaPa + GPI_EV_RING_OFF;
    ULONGLONG txRingPa = d->GpiDmaPa + GPI_TX_RING_OFF;
    ULONGLONG rxRingPa = d->GpiDmaPa + GPI_RX_RING_OFF;
    ULONGLONG txBufPa = d->GpiDmaPa + GPI_TX_BUF_OFF;
    ULONGLONG rxBufPa = d->GpiDmaPa + GPI_RX_BUF_OFF;
    PUCHAR txRing = d->GpiDmaMem + GPI_TX_RING_OFF;
    PUCHAR rxRing = d->GpiDmaMem + GPI_RX_RING_OFF;
    PUCHAR evRing = d->GpiDmaMem + GPI_EV_RING_OFF;
    GPI_TRE tre;
    BOOLEAN txDone = FALSE;
    BOOLEAN rxDone = FALSE;
    BOOLEAN txErr = FALSE;
    BOOLEAN trace = (d->SpiTxCount == 0 && d->SpiErrCount == 0);
    BOOLEAN evSeen = FALSE;
    BOOLEAN useDuplex = TRUE; // Always full-duplex on GPI SPI (BerlinWrite discards RX)

    if (!d->GpiActive || !d->Gpii || !d->GpiDmaMem) return STATUS_DEVICE_NOT_READY;
    if (!Len || Len > 2560 || !Tx) return STATUS_INVALID_PARAMETER;

    if (d->GpiStop == 1) {
        LogGpiFullDump(d, L"gpi-stop-1");
        return STATUS_CANCELLED;
    }

    RtlCopyMemory(d->GpiDmaMem + GPI_TX_BUF_OFF, Tx, Len);
    if (isDuplex || d->GpiStop == 2) RtlZeroMemory(d->GpiDmaMem + GPI_RX_BUF_OFF, Len);

    if (d->GpiStop == 2) {
        tre.dw[0] = (ULONG)rxBufPa;
        tre.dw[1] = (ULONG)(rxBufPa >> 32);
        tre.dw[2] = Len;
        tre.dw[3] = (TRE_TYPE_DMA << 16) | TRE_FLAGS_IEOT;
        NtRegBin(L"GpiPreRxTre0", &tre, sizeof(tre));
        LogTreHex(L"GpiRxTre0Hex", &tre);
        QueueTre(rxRing, &d->RxWp, &tre);

        NtRegDword(L"GpiPreCh1Rp", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiPreRxDbVal", (ULONG)(rxRingPa + d->RxWp));
        NtFlushBreadcrumb(L"gpi-stop2-pre-rx-db");

        KeMemoryBarrier();
        Wr32(d->Gpii, GPII_CH_DB_LSB(1), (ULONG)(rxRingPa + d->RxWp));
        NtFlushBreadcrumb(L"gpi-stop2-rx-db-rung");

        for (ULONG i = 0; i < 50000; i++) {
            ULONG hwRp = Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_4_RING_RP_LSB));
            if (hwRp != (ULONG)(evPa + d->EvRp) && !evSeen) {
                volatile GPI_TRE *ev = (volatile GPI_TRE *)(evRing + d->EvRp);
                GPI_TRE firstEv;
                firstEv.dw[0] = ev->dw[0];
                firstEv.dw[1] = ev->dw[1];
                firstEv.dw[2] = ev->dw[2];
                firstEv.dw[3] = ev->dw[3];
                NtRegBin(L"GpiFirstEv", &firstEv, sizeof(firstEv));
                LogTreHex(L"GpiFirstEvHex", &firstEv);
                NtFlushBreadcrumb(L"gpi-stop2-ev-seen");
                evSeen = TRUE;
            }
            KeStallExecutionProcessor(1);
        }
        LogGpiFullDump(d, L"gpi-stop-2-done");
        return STATUS_CANCELLED;
    }

    if (useDuplex) {
        tre.dw[0] = (ULONG)rxBufPa;
        tre.dw[1] = (ULONG)(rxBufPa >> 32);
        tre.dw[2] = Len;
        tre.dw[3] = (TRE_TYPE_DMA << 16) | TRE_FLAGS_IEOT;
        if (trace) {
            NtRegBin(L"GpiPreRxTre0", &tre, sizeof(tre));
            LogTreHex(L"GpiRxTre0Hex", &tre);
        }
        QueueTre(rxRing, &d->RxWp, &tre);
    }

    // 1. CONFIG0 TRE (8-bit word = 4, TX_PACK | RX_PACK, CPOL=0, CPHA=0, div=4 -> ~4.8 MHz)
    tre.dw[0] = 4UL | (1UL << 24) | (1UL << 25);
    tre.dw[1] = 0;
    tre.dw[2] = 4UL;
    tre.dw[3] = (TRE_TYPE_CONFIG0 << 16) | TRE_FLAGS_CHAIN;
    if (trace) {
        NtRegBin(L"GpiPreTxTre0", &tre, sizeof(tre));
        LogTreHex(L"GpiTxTre0Hex", &tre);
    }
    QueueTre(txRing, &d->TxWp, &tre);

    // 2. GO TRE (SPI_DUPLEX = 3, dw[2] = rx_len)
    tre.dw[0] = useDuplex ? 3UL : 1UL;
    tre.dw[1] = 0;
    tre.dw[2] = useDuplex ? Len : 0UL;
    tre.dw[3] = (TRE_TYPE_GO << 16) | TRE_FLAGS_CHAIN | (useDuplex ? TRE_FLAGS_LINK : 0);
    if (trace) {
        NtRegBin(L"GpiPreTxTre1", &tre, sizeof(tre));
        LogTreHex(L"GpiTxTre1Hex", &tre);
    }
    QueueTre(txRing, &d->TxWp, &tre);

    // 3. DMA TRE
    tre.dw[0] = (ULONG)txBufPa;
    tre.dw[1] = (ULONG)(txBufPa >> 32);
    tre.dw[2] = Len;
    tre.dw[3] = (TRE_TYPE_DMA << 16) | TRE_FLAGS_IEOT;
    if (trace) {
        NtRegBin(L"GpiPreTxTre2", &tre, sizeof(tre));
        LogTreHex(L"GpiTxTre2Hex", &tre);
    }
    QueueTre(txRing, &d->TxWp, &tre);

    if (trace) {
        NtRegDword(L"GpiPreEvCntxt0", Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_0_CONFIG)));
        NtRegDword(L"GpiPreCh0Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(0, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiPreCh1Cntxt0", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_0_CONFIG)));
        NtRegDword(L"GpiPreEvRp", Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiPreCh0Rp", Rd32(d->Gpii, GPII_CH_CNTXT(0, CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiPreCh1Rp", Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_4_RING_RP_LSB)));
        NtRegDword(L"GpiPreTxDbVal", (ULONG)(txRingPa + d->TxWp));
        NtRegDword(L"GpiPreRxDbVal", (ULONG)(rxRingPa + d->RxWp));
        NtRegDword(L"GpiPreSeGeniStat", Rd32(d->Se, SE_GENI_STATUS));
        NtRegDword(L"GpiPreSeDmaMode", Rd32(d->Se, SE_GENI_DMA_MODE_EN));
        NtRegDword(L"GpiPreSeGsiEventEn", Rd32(d->Se, SE_GSI_EVENT_EN));
        NtFlushBreadcrumb(L"gpi-pre-db");
    }

    KeMemoryBarrier();
    if (useDuplex) {
        Wr32(d->Gpii, GPII_CH_DB_LSB(1), (ULONG)(rxRingPa + d->RxWp));
        if (trace) NtFlushBreadcrumb(L"gpi-rx-db-rung");
    }
    Wr32(d->Gpii, GPII_CH_DB_LSB(0), (ULONG)(txRingPa + d->TxWp));
    if (trace) NtFlushBreadcrumb(L"gpi-tx-db-rung");

    // 0.32: the DMA runs on its own; ~1.7 us/byte at the 4.8 MHz serial clock. Sleep through the bulk of a large
    // frame read instead of spinning (a 1990-byte frame spun ~3.5 ms of CPU per frame).
    if (d->GpiSleepMinLen && Len >= d->GpiSleepMinLen && KeGetCurrentIrql() == PASSIVE_LEVEL && d->GpiStop != 3) {
        ULONG estUs = (Len * 5UL) / 3UL;
        if (estUs > 1500UL) {
            LARGE_INTEGER dl;
            dl.QuadPart = -(LONGLONG)(estUs - 1000UL) * 10LL;
            KeDelayExecutionThread(KernelMode, FALSE, &dl);
            d->GpiSleepCount++;
        }
    }

    {
        ULONG pollCount = (d->GpiStop == 3) ? 50000UL : 250000UL;
        for (ULONG i = 0; i < pollCount; i++) {
            ULONG hwRp = Rd32(d->Gpii, GPII_EV_CNTXT(CNTXT_4_RING_RP_LSB));
            ULONG swRp = (ULONG)(evPa + d->EvRp);

            if (hwRp != swRp) {
                while (hwRp != (ULONG)(evPa + d->EvRp)) {
                    volatile GPI_TRE *ev = (volatile GPI_TRE *)(evRing + d->EvRp);
                    ULONG dw2 = ev->dw[2];
                    ULONG dw3 = ev->dw[3];
                    ULONG type = (dw3 >> 16) & 0xFFUL;
                    ULONG chid = (dw3 >> 24) & 0xFFUL;
                    ULONG code = (dw2 >> 24) & 0xFFUL;

                    if (trace && !evSeen) {
                        GPI_TRE firstEv;
                        firstEv.dw[0] = ev->dw[0];
                        firstEv.dw[1] = ev->dw[1];
                        firstEv.dw[2] = dw2;
                        firstEv.dw[3] = dw3;
                        NtRegBin(L"GpiFirstEv", &firstEv, sizeof(firstEv));
                        LogTreHex(L"GpiFirstEvHex", &firstEv);
                        NtFlushBreadcrumb(L"gpi-ev-seen");
                        evSeen = TRUE;
                    }

                    if (type == EV_TYPE_XFER_COMPL || type == EV_TYPE_IMMED_DATA) {
                        if (chid == 0) {
                            txDone = TRUE;
                            if (code == TCE_UNEXP_ERR) txErr = TRUE;
                        } else if (chid == 1) {
                            rxDone = TRUE;
                            if (code == TCE_UNEXP_ERR) txErr = TRUE;
                        }
                    }
                    d->EvRp = (d->EvRp + GPI_TRE_SIZE) % GPI_EV_RING_LEN;
                    d->EvWp = (d->EvWp + GPI_TRE_SIZE) % GPI_EV_RING_LEN;
                }
                KeMemoryBarrier();
                Wr32(d->Gpii, GPII_EV_DB_LSB, (ULONG)(evPa + d->EvWp));
                Wr32(d->Gpii, GPII_SRC_IEOB_IRQ_CLR, 1UL);

                if (txDone && (!useDuplex || rxDone) && d->GpiStop != 3) break;
            }
            KeStallExecutionProcessor(1);
        }
    }

    if (d->GpiStop == 3) {
        LogGpiFullDump(d, L"gpi-stop-3-done");
        return STATUS_CANCELLED;
    }

    if (!txDone || (useDuplex && !rxDone) || txErr) {
        if (d->SpiErrCount == 0) {
            NtRegDword(L"GpiFailReason", txErr ? 2UL : 3UL);
            NtRegDword(L"GpiFailLen", Len);
            NtRegDword(L"GpiFailDuplex", useDuplex ? 1UL : 0UL);
            LogGpiSnapshot(d, L"Fail");
        }
        d->SpiErrCount++;
        return txErr ? STATUS_IO_DEVICE_ERROR : STATUS_IO_TIMEOUT;
    }

    if (useDuplex) {
        ULONG targetRxRp = (ULONG)(rxRingPa + d->RxWp);
        for (ULONG j = 0; j < 5000; j++) {
            if (Rd32(d->Gpii, GPII_CH_CNTXT(1, CNTXT_4_RING_RP_LSB)) == targetRxRp)
                break;
            KeStallExecutionProcessor(1);
        }
        KeMemoryBarrier();
        if (Rx) RtlCopyMemory(Rx, d->GpiDmaMem + GPI_RX_BUF_OFF, Len);
    }

    if (trace) NtFlushBreadcrumb(L"gpi-xfer-done");
    d->SpiTxCount++;
    if (isDuplex) d->SpiRxCount++;
    return STATUS_SUCCESS;
}
