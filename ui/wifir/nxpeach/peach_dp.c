#include <ntifs.h>
#include "nxpeach.h"

// QCC2072 / Peach v2 datapath SRNG, WBM idle link, and CMEM cookie conversion setup,
// kept polled (MSI disabled) until WMI READY brings up the firmware control plane.
enum {
    DpWindowSelect = 0x3278,
    DpWindowStart = 0x80000,
    DpWindowEnable = 0x40000000UL,
    DpShadowBase = 0x8fc,
    DpWbmIdleShadowIndex = 7,

    DpDefaultCmemBase = 0x00113000UL,
    DpWbmBase = 0x00a34000UL,
    DpReoBase = 0x00a38000UL,
    DpTclBase = 0x00a44000UL,

    DpSptPages = 280,
    DpSptSlabPages = 32,
    DpSptSlabCount = (DpSptPages + DpSptSlabPages - 1) / DpSptSlabPages,

    DpLinkDescEntries = 32768,
    DpLinkDescBanks = 8,
    DpLinkDescPerBank = DpLinkDescEntries / DpLinkDescBanks,
    DpLinkDescSize = 128,
    DpLinkDescAlign = 128,
    DpLinkDescStart = 0x4000,
    DpLinkDescShift = 3,
    DpRbmDev0IdleDesc = 1,

    DpRingBaseHigh = 0x04,
    DpRingIdReg = 0x08,
    DpRingMisc = 0x10,
    DpRingHpAddr = 0x14,
    DpRingTpAddr = 0x1c,
    DpRingProdInt = 0x24,
    DpRingConsIntIx0 = 0x30,
    DpRingConsIntIx1 = 0x34,
    DpRingTpOffset = 0x04,
    DpRingMiscEnable = 0x40,
    DpRingMiscLoopDisable = 0x02,
    DpRingMiscIdDisable = 0x01,

    DpReoGenEnable = 0x0000,
    DpReoDestCtrlIx2 = 0x000c,
    DpReoDestCtrlIx3 = 0x0010,
    DpReoSwCookieCfg0 = 0x006c,
    DpReoSwCookieCfg1 = 0x0070,
    DpReoAgingThresIx0 = 0x0b2c,
    DpReoAgingThresIx1 = 0x0b30,
    DpReoAgingThresIx2 = 0x0b34,
    DpReoAgingThresIx3 = 0x0b38,
    DpReoMiscCtrl = 0x0ba0,
    DpReoDestRingBase = 0x0500,
    DpReoDestHpBase = 0x3048,

    DpWbmSwCookieCfg0 = 0x0040,
    DpWbmSwCookieCfg1 = 0x0044,
    DpWbmSwCookieCfg2 = 0x0090,
    DpWbmSwCookieConvertCfg = 0x0094,
    DpWbm2SwBase = 0x0e08,
    DpWbm2SwHpBase = 0x30c8,

    DpTclCmnCtrl = 0x0020,
    DpTclDscpTidMap = 0x0240,
    DpTclDataBase = 0x0918,
    DpTclDataHpBase = 0x2000,

    DpRdpMaxRings = 256,
    DpDscpTidTblBytes = 24,
    DpDscpTidEntries = 32,

    RxRefill = 0, RxMac0, RxMac1, RxError, RxMonitor0, RxMonitor1,
    RxLmacBase = 160, RxBufferBytes = 2048, RxRefillEntries = 4096,
    RxBuffers = RxRefillEntries - 1, RxMonitorBuffers = 1023,
    RxSlabBuffers = 32, RxDataSlabs = (RxBuffers + RxSlabBuffers - 1) / RxSlabBuffers,
    RxMonSlabs = (2 * RxMonitorBuffers + RxSlabBuffers - 1) / RxSlabBuffers,
    RxRbm = 6, RxReapBudget = 64, RxStatusDoneTag = 0x126,
    RxMaxLinks = 16, RxLinkHeaderType = 6, RxWbmPutIdle = 0x44,
    QccRxPaddingWord = 44, QccRxLength = 76, QccRxDecap = 80, QccRxRssi = 92,
    QccRxFrequency = 104, QccRxError = 124,
    QccRxDone = 128,
    RxDiagDma = 0, RxDiagWbm, RxDiagExcept, RxDiagReo0, RxDiagMon0 = 11,
    RxTagPacket = 0x9e, RxTagMpdu = 0xc2, RxTagMsduEnd = 0xc5, RxTagHeader = 0xc9,
    RxHeaderPrefix = 16, RxHeaderMax = 112
};

// HTT ring IDs and target pdev numbering from ath12k_dp_tx_get_ring_id_type.
static const PEACH_HTT_RX_RING LmacRings[PEACH_HTT_RX_RINGS] = {
    {160, 0, 5, 2, RxRefillEntries, 2, 0, 0, 0}, // Common host-to-firmware buffer supply.
    {161, 1, 0, 1, 2048, 2, 0, 0, 0}, // Firmware fills these two MAC buffer rings.
    {169, 2, 0, 1, 2048, 2, 0, 0, 0},
    {186, 1, 7, 0, 1024, 8, 0, 0, 0},
    {185, 1, 1, 1, 1024, 2, 0, 0, 0},
    {193, 2, 1, 1, 1024, 2, 0, 0, 0}
};

typedef enum {
    DpRingSw2WbmRel = 0,
    DpRingTclCmd,
    DpRingTclStatus,
    DpRingTclData0,
    DpRingTclData1,
    DpRingTclData2,
    DpRingTxComp0,
    DpRingTxComp2,
    DpRingTxComp4,
    DpRingReoReinject,
    DpRingRxRel,
    DpRingReoExcept,
    DpRingReoCmd,
    DpRingReoStatus,
    DpRingReoDst0,
    DpRingReoDst1,
    DpRingReoDst2,
    DpRingReoDst3,
    DpRingReoDst4,
    DpRingReoDst5,
    DpRingReoDst6,
    DpRingReoDst7,
    DpRingCount
} PEACH_DP_RING_INDEX;

typedef struct {
    ULONG RingId;
    ULONG Entries;
    ULONG EntryWords;
    ULONG R0Base;
    ULONG R2Base;
    BOOLEAN DeviceProduces;
    BOOLEAN PdevStage;
    BOOLEAN InitReoCmdIds;
} PEACH_DP_RING_SPEC;

static const PEACH_DP_RING_SPEC DpRingSpecs[DpRingCount] = {
    { 121,   64,  8, DpWbmBase + 0x037c,              DpWbmBase + 0x3010,           FALSE, FALSE, FALSE },
    {  40,   32,  7, DpTclBase + 0x0b70,              DpTclBase + 0x2028,           FALSE, FALSE, FALSE },
    {  42,   32,  9, DpTclBase + 0x0d50,              DpTclBase + 0x2048,           TRUE,  FALSE, FALSE },
    {  24,  512,  8, DpTclBase + DpTclDataBase + 0x000, DpTclBase + DpTclDataHpBase + 0x00, FALSE, FALSE, FALSE },
    {  25,  512,  8, DpTclBase + DpTclDataBase + 0x078, DpTclBase + DpTclDataHpBase + 0x08, FALSE, FALSE, FALSE },
    {  26,  512,  8, DpTclBase + DpTclDataBase + 0x0f0, DpTclBase + DpTclDataHpBase + 0x10, FALSE, FALSE, FALSE },
    { 128, 8192,  8, DpWbmBase + DpWbm2SwBase + 0 * 0x78, DpWbmBase + DpWbm2SwHpBase + 0 * 8, TRUE, FALSE, FALSE },
    { 130, 8192,  8, DpWbmBase + DpWbm2SwBase + 2 * 0x78, DpWbmBase + DpWbm2SwHpBase + 2 * 8, TRUE, FALSE, FALSE },
    { 132, 8192,  8, DpWbmBase + DpWbm2SwBase + 4 * 0x78, DpWbmBase + DpWbm2SwHpBase + 4 * 8, TRUE, FALSE, FALSE },
    {  16,   32,  8, DpReoBase + 0x0320,              DpReoBase + 0x3028,           FALSE, FALSE, FALSE },
    { 131, 1024,  8, DpWbmBase + DpWbm2SwBase + 3 * 0x78, DpWbmBase + DpWbm2SwHpBase + 3 * 8, TRUE, FALSE, FALSE },
    {   0,  128,  8, DpReoBase + 0x08c0,              DpReoBase + 0x3088,           TRUE,  FALSE, FALSE },
    {  20,  128, 10, DpReoBase + 0x02a8,              DpReoBase + 0x3020,           FALSE, FALSE, TRUE  },
    {  21,  256, 28, DpReoBase + 0x0aa0,              DpReoBase + 0x30a8,           TRUE,  FALSE, FALSE },
    {   1, 2048,  8, DpReoBase + DpReoDestRingBase + 0 * 0x78, DpReoBase + DpReoDestHpBase + 0 * 8, TRUE, TRUE, FALSE },
    {   2, 2048,  8, DpReoBase + DpReoDestRingBase + 1 * 0x78, DpReoBase + DpReoDestHpBase + 1 * 8, TRUE, TRUE, FALSE },
    {   3, 2048,  8, DpReoBase + DpReoDestRingBase + 2 * 0x78, DpReoBase + DpReoDestHpBase + 2 * 8, TRUE, TRUE, FALSE },
    {   4, 2048,  8, DpReoBase + DpReoDestRingBase + 3 * 0x78, DpReoBase + DpReoDestHpBase + 3 * 8, TRUE, TRUE, FALSE },
    {   5, 2048,  8, DpReoBase + DpReoDestRingBase + 4 * 0x78, DpReoBase + DpReoDestHpBase + 4 * 8, TRUE, TRUE, FALSE },
    {   6, 2048,  8, DpReoBase + DpReoDestRingBase + 5 * 0x78, DpReoBase + DpReoDestHpBase + 5 * 8, TRUE, TRUE, FALSE },
    {   7, 2048,  8, DpReoBase + DpReoDestRingBase + 6 * 0x78, DpReoBase + DpReoDestHpBase + 6 * 8, TRUE, TRUE, FALSE },
    {   8, 2048,  8, DpReoBase + DpReoDestRingBase + 7 * 0x78, DpReoBase + DpReoDestHpBase + 7 * 8, TRUE, TRUE, FALSE }
};

struct _PEACH_DP {
    PEACH_DEVICE *Device;
    PEACH_DMA Rdp;
    PEACH_DMA SptSlabs[DpSptSlabCount];
    PEACH_DMA WbmIdleRing;
    PEACH_DMA LinkBanks[DpLinkDescBanks];
    PEACH_DMA Rings[DpRingCount];
    PEACH_DMA RxWrp, RxLmac[PEACH_HTT_RX_RINGS], RxData[RxDataSlabs], RxMon[RxMonSlabs];
    ULONG RxCursor[PEACH_HTT_RX_RINGS], DpConsumer[DpRingCount];
    ULONG RxHead, RxPendingRead, RxPendingUsed;
    ULONG RxMonHead[2], RxMonReap[2], RxLinkHead;
    BOOLEAN RxRefillEmpty;
    USHORT RxCookies[RxBuffers], RxPending[RxBuffers];
    PEACH_HTT_RX_STATS RxStats;
    PEACH_RX_DIAG RxDiag[PEACH_RX_DIAG_RINGS];
    ULONG RxReasons[36], RxLinkLayout[4];
    PEACH_DMA StaTx;              // StaTxCount x StaTxSlotBytes, slot i = cookie base + i
    ULONG StaTxHead, StaTxCount, StaTxUsed, StaTxNext, StaTxLastSlot, StaTxBank, StaTxInflightMax;
    BOOLEAN StaTxMulticast[128], StaTxBusy[128];
    NTSTATUS StaTxStatus, StaTxSlotStatus[128];
    ULONG StaTxOk, StaTxFail, StaTxReason[2][16];
    VOID (*DataRx)(PVOID, const UCHAR *, ULONG, ULONG);
    ULONG TxLast[4][8], TxLastCount, StaTxLastInfo, StaTxLastW3;
    ULONG WbmLast[4][8], WbmLastCount; // owner 0.19.0.10: raw RX WBM release descriptors // owner 0.19.0.4: raw WBM2SW0 TX completion words
    ULONG RxLast[4][8], RxLastCount; // owner 0.19.0.3: first REO frames: msdu,mpdu,err,decap,len,pad,fc,path
    BOOLEAN RxPublished;
    BOOLEAN Published;
    ULONG SavedWindow;
    ULONG CurrentWindow;
    BOOLEAN WindowSaved;
};

static ULONG
ReadBar(PEACH_DP *dp, ULONG Offset)
{
    return READ_REGISTER_ULONG((PULONG)(dp->Device->Bar + Offset));
}

static VOID
WriteBar(PEACH_DP *dp, ULONG Offset, ULONG Value)
{
    WRITE_REGISTER_ULONG((PULONG)(dp->Device->Bar + Offset), Value);
}

static NTSTATUS
EnterWindowed(PEACH_DP *dp)
{
    ULONG current = ReadBar(dp, DpWindowSelect);

    if (current == MAXULONG)
        return STATUS_DEVICE_NOT_CONNECTED;
    dp->SavedWindow = current;
    dp->CurrentWindow = current;
    dp->WindowSaved = TRUE;
    return STATUS_SUCCESS;
}

static VOID
LeaveWindowed(PEACH_DP *dp)
{
    if (dp->WindowSaved && !PeachMhiStopped(dp->Device) &&
        ReadBar(dp, DpWindowSelect) != MAXULONG) {
        WriteBar(dp, DpWindowSelect, dp->SavedWindow);
        (void)ReadBar(dp, DpWindowSelect);
    }
    dp->WindowSaved = FALSE;
}

static NTSTATUS
SelectWindowFor(PEACH_DP *dp, ULONG AbsAddr)
{
    ULONG win = (AbsAddr >> 19) & 0x3fUL;
    ULONG desired = (dp->SavedWindow & ~0x3fUL) | DpWindowEnable | win;

    if (PeachMhiStopped(dp->Device))
        return STATUS_CANCELLED;
    if (dp->CurrentWindow != desired) {
        ULONG readback;

        WriteBar(dp, DpWindowSelect, desired);
        readback = ReadBar(dp, DpWindowSelect);
        if (readback == MAXULONG)
            return STATUS_DEVICE_NOT_CONNECTED;
        if (readback != desired)
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        dp->CurrentWindow = desired;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
ReadAbs(PEACH_DP *dp, ULONG AbsAddr, ULONG *Value, ULONG *LastReg)
{
    NTSTATUS status;
    ULONG val;

    if (LastReg)
        *LastReg = AbsAddr;
    if (AbsAddr < DpWindowStart) {
        val = ReadBar(dp, AbsAddr);
        if (val == MAXULONG)
            return STATUS_DEVICE_NOT_CONNECTED;
        *Value = val;
        return STATUS_SUCCESS;
    }
    status = SelectWindowFor(dp, AbsAddr);
    if (!NT_SUCCESS(status))
        return status;
    val = ReadBar(dp, DpWindowStart + (AbsAddr & 0x7ffffUL));
    if (val == MAXULONG)
        return STATUS_DEVICE_NOT_CONNECTED;
    *Value = val;
    return STATUS_SUCCESS;
}

static NTSTATUS
WriteAbs(PEACH_DP *dp, ULONG AbsAddr, ULONG Value, ULONG *LastReg)
{
    NTSTATUS status;

    if (LastReg)
        *LastReg = AbsAddr;
    if (AbsAddr < DpWindowStart) {
        if (PeachMhiStopped(dp->Device))
            return STATUS_CANCELLED;
        WriteBar(dp, AbsAddr, Value);
        return STATUS_SUCCESS;
    }
    status = SelectWindowFor(dp, AbsAddr);
    if (!NT_SUCCESS(status))
        return status;
    WriteBar(dp, DpWindowStart + (AbsAddr & 0x7ffffUL), Value);
    return STATUS_SUCCESS;
}

static NTSTATUS
CheckRingIdle(PEACH_DP *dp, ULONG R0Base, ULONG RingId, ULONG *LastReg, ULONG *LastRingId)
{
    ULONG misc = 0;
    NTSTATUS status;

    if (LastRingId)
        *LastRingId = RingId;
    status = ReadAbs(dp, R0Base + DpRingMisc, &misc, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    if (misc & DpRingMiscEnable)
        return STATUS_DEVICE_BUSY;
    return STATUS_SUCCESS;
}

static NTSTATUS
ProgramSrng(PEACH_DP *dp, ULONGLONG RingBase, ULONG RingId, ULONG Entries, ULONG EntryWords,
            ULONG R0Base, ULONG R2Base, BOOLEAN DeviceProduces, BOOLEAN IsWbmIdleLink,
            ULONG *LastReg, ULONG *LastRingId)
{
    ULONGLONG ptrAddr = (ULONGLONG)dp->Rdp.Logical.QuadPart + (ULONGLONG)RingId * sizeof(ULONG);
    ULONG baseLo = (ULONG)(RingBase & 0xffffffffULL);
    ULONG baseHi = (ULONG)((RingBase >> 32) & 0xffULL);
    ULONG ringWords = Entries * EntryWords;
    ULONG misc = DpRingMiscEnable;
    ULONG readback = 0;
    NTSTATUS status;

    if (LastRingId)
        *LastRingId = RingId;
    status = CheckRingIdle(dp, R0Base, RingId, LastReg, LastRingId);
    if (!NT_SUCCESS(status))
        return status;

    dp->Published = TRUE;
    dp->Device->Bhi.Retained = TRUE;
    KeMemoryBarrier();

    status = WriteAbs(dp, R0Base, baseLo, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    status = WriteAbs(dp, R0Base + DpRingBaseHigh, baseHi | (ringWords << 8), LastReg);
    if (!NT_SUCCESS(status))
        return status;

    if (DeviceProduces) {
        status = WriteAbs(dp, R0Base + DpRingIdReg, (RingId << 8) | EntryWords, LastReg);
        if (!NT_SUCCESS(status))
            return status;
        status = WriteAbs(dp, R0Base + DpRingProdInt, 0, LastReg);
        if (!NT_SUCCESS(status))
            return status;
        status = WriteAbs(dp, R0Base + DpRingHpAddr, (ULONG)(ptrAddr & 0xffffffffULL), LastReg);
        if (!NT_SUCCESS(status))
            return status;
        status = WriteAbs(dp, R0Base + DpRingHpAddr + 4, (ULONG)(ptrAddr >> 32), LastReg);
        if (!NT_SUCCESS(status))
            return status;
    } else {
        status = WriteAbs(dp, R0Base + DpRingIdReg, EntryWords, LastReg);
        if (!NT_SUCCESS(status))
            return status;
        status = WriteAbs(dp, R0Base + DpRingConsIntIx0, 0, LastReg);
        if (!NT_SUCCESS(status))
            return status;
        status = WriteAbs(dp, R0Base + DpRingConsIntIx1, 0, LastReg);
        if (!NT_SUCCESS(status))
            return status;
        if (!IsWbmIdleLink) {
            status = WriteAbs(dp, R0Base + DpRingTpAddr, (ULONG)(ptrAddr & 0xffffffffULL), LastReg);
            if (!NT_SUCCESS(status))
                return status;
            status = WriteAbs(dp, R0Base + DpRingTpAddr + 4, (ULONG)(ptrAddr >> 32), LastReg);
            if (!NT_SUCCESS(status))
                return status;
        }
        misc |= DpRingMiscLoopDisable;
        if (IsWbmIdleLink)
            misc |= DpRingMiscIdDisable;
    }

    status = WriteAbs(dp, R2Base, 0, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    status = WriteAbs(dp, R2Base + DpRingTpOffset, 0, LastReg);
    if (!NT_SUCCESS(status))
        return status;

    status = ReadAbs(dp, R0Base, &readback, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    if (readback != baseLo)
        return STATUS_DEVICE_PROTOCOL_ERROR;

    status = WriteAbs(dp, R0Base + DpRingMisc, misc, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    status = ReadAbs(dp, R0Base + DpRingMisc, &readback, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    return (readback & misc) == misc ? STATUS_SUCCESS : STATUS_DEVICE_PROTOCOL_ERROR;
}

static NTSTATUS
InitWbmIdleLinks(PEACH_DP *dp, ULONG *LastReg, ULONG *LastRingId)
{
    ULONG *desc = dp->WbmIdleRing.Va;
    ULONG b, posted = 0;
    NTSTATUS status;

    status = ProgramSrng(dp, (ULONGLONG)dp->WbmIdleRing.Logical.QuadPart, 120,
                         DpLinkDescEntries, 2, DpWbmBase + 0x0d3c, DpWbmBase + 0x30b8,
                         FALSE, TRUE, LastReg, LastRingId);
    if (!NT_SUCCESS(status))
        return status;

    for (b = 0; b < DpLinkDescBanks; ++b) {
        ULONGLONG bankBase = (ULONGLONG)dp->LinkBanks[b].Logical.QuadPart;
        ULONG alignPad = (DpLinkDescAlign - (ULONG)(bankBase & (DpLinkDescAlign - 1))) &
                         (DpLinkDescAlign - 1);
        ULONGLONG paddr = bankBase + alignPad;
        ULONG remaining = DpLinkDescPerBank;

        if (b == DpLinkDescBanks - 1 && posted + remaining >= DpLinkDescEntries)
            remaining = (DpLinkDescEntries - 1) - posted;
        while (remaining) {
            ULONG cookie = ((remaining + DpLinkDescStart) << DpLinkDescShift) | b;

            desc[posted * 2] = (ULONG)(paddr & 0xffffffffULL);
            desc[posted * 2 + 1] = ((ULONG)(paddr >> 32) & 0xffUL) |
                                   (DpRbmDev0IdleDesc << 8) |
                                   (cookie << 12);
            ++posted;
            --remaining;
            paddr += DpLinkDescSize;
        }
    }

    KeMemoryBarrier();
    return WriteAbs(dp, DpShadowBase + DpWbmIdleShadowIndex * sizeof(ULONG), posted * 2, LastReg);
}

static NTSTATUS
InitCmemPpt(PEACH_DP *dp, ULONG CmemBase, ULONG *LastReg)
{
    ULONG i, verify = 0;
    NTSTATUS status;

    dp->Published = TRUE;
    dp->Device->Bhi.Retained = TRUE;
    KeMemoryBarrier();

    for (i = 0; i < DpSptPages; ++i) {
        PEACH_DMA *slab = &dp->SptSlabs[i / DpSptSlabPages];
        ULONGLONG pageAddr = (ULONGLONG)slab->Logical.QuadPart +
                             (ULONGLONG)(i % DpSptSlabPages) * PAGE_SIZE;

        if (pageAddr & (PAGE_SIZE - 1))
            return STATUS_DATATYPE_MISALIGNMENT;
        status = WriteAbs(dp, CmemBase + i * sizeof(ULONG), (ULONG)(pageAddr >> 12), LastReg);
        if (!NT_SUCCESS(status))
            return status;
    }

    status = ReadAbs(dp, CmemBase, &verify, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    if (verify != (ULONG)(dp->SptSlabs[0].Logical.QuadPart >> 12))
        return STATUS_DEVICE_PROTOCOL_ERROR;
    return STATUS_SUCCESS;
}

static NTSTATUS
InitReoHw(PEACH_DP *dp, ULONG *LastReg)
{
    ULONG val = 0;
    ULONG ringHash = 0x43214321UL; // HAL_HASH_ROUTING_RING_SW1..SW4 repeated twice.
    NTSTATUS status;

    status = ReadAbs(dp, DpReoBase + DpReoGenEnable, &val, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    status = WriteAbs(dp, DpReoBase + DpReoGenEnable, val | 0x0cUL, LastReg);
    if (!NT_SUCCESS(status))
        return status;

    status = ReadAbs(dp, DpReoBase + DpReoMiscCtrl, &val, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    val &= ~0x01fe0000UL; // Route FRAG and BAR frames to REO2SW0 (ring 0).
    status = WriteAbs(dp, DpReoBase + DpReoMiscCtrl, val, LastReg);
    if (!NT_SUCCESS(status))
        return status;

    status = WriteAbs(dp, DpReoBase + DpReoAgingThresIx0, 100000UL, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    status = WriteAbs(dp, DpReoBase + DpReoAgingThresIx1, 100000UL, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    status = WriteAbs(dp, DpReoBase + DpReoAgingThresIx2, 100000UL, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    status = WriteAbs(dp, DpReoBase + DpReoAgingThresIx3, 40000UL, LastReg);
    if (!NT_SUCCESS(status))
        return status;

    status = WriteAbs(dp, DpReoBase + DpReoDestCtrlIx2, ringHash, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    return WriteAbs(dp, DpReoBase + DpReoDestCtrlIx3, ringHash, LastReg);
}

static NTSTATUS
InitDscpTidMaps(PEACH_DP *dp, ULONG *LastReg)
{
    ULONG ctrl = 0;
    ULONG id, i;
    UCHAR mapBytes[DpDscpTidTblBytes];
    NTSTATUS status;

    for (i = 0; i < DpDscpTidTblBytes; i += 3) {
        ULONG tid = i / 3;
        ULONG packed = tid | (tid << 3) | (tid << 6) | (tid << 9) |
                       (tid << 12) | (tid << 15) | (tid << 18) | (tid << 21);

        mapBytes[i] = (UCHAR)(packed & 0xffUL);
        mapBytes[i + 1] = (UCHAR)((packed >> 8) & 0xffUL);
        mapBytes[i + 2] = (UCHAR)((packed >> 16) & 0xffUL);
    }

    status = ReadAbs(dp, DpTclBase + DpTclCmnCtrl, &ctrl, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    ctrl |= (1UL << 23);
    status = WriteAbs(dp, DpTclBase + DpTclCmnCtrl, ctrl, LastReg);
    if (!NT_SUCCESS(status))
        return status;

    for (id = 0; id < DpDscpTidEntries; ++id) {
        ULONG base = DpTclBase + DpTclDscpTidMap + id * DpDscpTidTblBytes;

        for (i = 0; i < DpDscpTidTblBytes; i += 4) {
            ULONG word;

            RtlCopyMemory(&word, mapBytes + i, sizeof(word));
            status = WriteAbs(dp, base + i, word, LastReg);
            if (!NT_SUCCESS(status))
                return status;
        }
    }

    status = ReadAbs(dp, DpTclBase + DpTclCmnCtrl, &ctrl, LastReg);
    if (!NT_SUCCESS(status))
        return status;
    ctrl &= ~(1UL << 23);
    return WriteAbs(dp, DpTclBase + DpTclCmnCtrl, ctrl, LastReg);
}

NTSTATUS
PeachDpAllocate(PEACH_DEVICE *p, PEACH_DP **OutDp)
{
    PEACH_DP *dp = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*dp), 'pdPN');
    NTSTATUS status;
    ULONG i;

    *OutDp = NULL;
    if (!dp)
        return STATUS_INSUFFICIENT_RESOURCES;
    dp->Device = p;

    status = PeachAllocateDma(p, &dp->Rdp, PAGE_SIZE);
    for (i = 0; NT_SUCCESS(status) && i < DpSptSlabCount; ++i) {
        status = PeachAllocateDma(p, &dp->SptSlabs[i], DpSptSlabPages * PAGE_SIZE);
        if (NT_SUCCESS(status) && (dp->SptSlabs[i].Logical.LowPart & (PAGE_SIZE - 1)))
            status = STATUS_DATATYPE_MISALIGNMENT;
    }
    if (NT_SUCCESS(status))
        status = PeachAllocateDma(p, &dp->WbmIdleRing, DpLinkDescEntries * 2 * sizeof(ULONG));
    for (i = 0; NT_SUCCESS(status) && i < DpLinkDescBanks; ++i) {
        status = PeachAllocateDma(p, &dp->LinkBanks[i],
                                  DpLinkDescPerBank * DpLinkDescSize + DpLinkDescAlign);
    }
    for (i = 0; NT_SUCCESS(status) && i < DpRingCount; ++i) {
        ULONG bytes = DpRingSpecs[i].Entries * DpRingSpecs[i].EntryWords * sizeof(ULONG);

        status = PeachAllocateDma(p, &dp->Rings[i], bytes);
    }

    if (!NT_SUCCESS(status)) {
        PeachDpCleanup(dp);
        return status;
    }
    *OutDp = dp;
    return STATUS_SUCCESS;
}

NTSTATUS
PeachDpInitCommon(PEACH_DP *dp, ULONG *LastReg, ULONG *LastRingId, ULONG *CmemBaseUsed)
{
    ULONG cmemBase = dp->Device->CmemBase ? dp->Device->CmemBase : DpDefaultCmemBase;
    NTSTATUS status;
    ULONG i;

    if (CmemBaseUsed)
        *CmemBaseUsed = cmemBase;

    status = EnterWindowed(dp);
    if (!NT_SUCCESS(status))
        return status;

    status = CheckRingIdle(dp, DpWbmBase + 0x0d3c, 120, LastReg, LastRingId);
    for (i = 0; NT_SUCCESS(status) && i < DpRingCount; ++i) {
        status = CheckRingIdle(dp, DpRingSpecs[i].R0Base, DpRingSpecs[i].RingId,
                               LastReg, LastRingId);
    }
    if (!NT_SUCCESS(status))
        goto exit;

    status = InitWbmIdleLinks(dp, LastReg, LastRingId);
    if (!NT_SUCCESS(status))
        goto exit;

    status = InitCmemPpt(dp, cmemBase, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;

    for (i = 0; i < DpRingCount; ++i) {
        const PEACH_DP_RING_SPEC *spec = &DpRingSpecs[i];

        if (spec->PdevStage)
            continue;
        if (spec->InitReoCmdIds) {
            ULONG *cmdWords = dp->Rings[i].Va;
            ULONG j;

            for (j = 0; j < spec->Entries; ++j)
                cmdWords[j * spec->EntryWords + 1] = j + 1;
        }
        status = ProgramSrng(dp, (ULONGLONG)dp->Rings[i].Logical.QuadPart, spec->RingId,
                             spec->Entries, spec->EntryWords, spec->R0Base, spec->R2Base,
                             spec->DeviceProduces, FALSE, LastReg, LastRingId);
        if (!NT_SUCCESS(status))
            goto exit;
    }

    status = InitReoHw(dp, LastReg);
    if (NT_SUCCESS(status))
        status = InitDscpTidMaps(dp, LastReg);

exit:
    LeaveWindowed(dp);
    return status;
}

NTSTATUS
PeachDpInitPdev(PEACH_DP *dp, ULONG *LastReg, ULONG *LastRingId)
{
    ULONG cmemBase = dp->Device->CmemBase ? dp->Device->CmemBase : DpDefaultCmemBase;
    ULONG val = 0;
    ULONG reoCookieCfg1 = (0x10UL) | (19UL << 8) | (8UL << 13) | (1UL << 18) | (1UL << 19) | (1UL << 20);
    ULONG wbmCookieCfg1 = (0x10UL) | (19UL << 8) | (8UL << 13) | (1UL << 18);
    ULONG wbm2swEn = (1UL << 1) | (1UL << 3) | (1UL << 4) | (1UL << 5) | (1UL << 8);
    NTSTATUS status;
    ULONG i;

    status = EnterWindowed(dp);
    if (!NT_SUCCESS(status))
        return status;

    // ath12k_wifi7_hal_cc_config: REO and WBM cookie conversion against CMEM PPT.
    status = WriteAbs(dp, DpReoBase + DpReoSwCookieCfg0, cmemBase, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;
    status = WriteAbs(dp, DpReoBase + DpReoSwCookieCfg1, reoCookieCfg1, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;
    status = WriteAbs(dp, DpWbmBase + DpWbmSwCookieCfg0, cmemBase, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;
    status = WriteAbs(dp, DpWbmBase + DpWbmSwCookieCfg1, wbmCookieCfg1, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;

    status = ReadAbs(dp, DpWbmBase + DpWbmSwCookieCfg2, &val, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;
    status = WriteAbs(dp, DpWbmBase + DpWbmSwCookieCfg2, val | 0x0bUL, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;

    status = ReadAbs(dp, DpWbmBase + DpWbmSwCookieConvertCfg, &val, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;
    status = WriteAbs(dp, DpWbmBase + DpWbmSwCookieConvertCfg, val | wbm2swEn, LastReg);
    if (!NT_SUCCESS(status))
        goto exit;

    for (i = 0; i < DpRingCount; ++i) {
        const PEACH_DP_RING_SPEC *spec = &DpRingSpecs[i];

        if (!spec->PdevStage)
            continue;
        status = ProgramSrng(dp, (ULONGLONG)dp->Rings[i].Logical.QuadPart, spec->RingId,
                             spec->Entries, spec->EntryWords, spec->R0Base, spec->R2Base,
                             spec->DeviceProduces, FALSE, LastReg, LastRingId);
        if (!NT_SUCCESS(status))
            goto exit;
    }

exit:
    LeaveWindowed(dp);
    return status;
}

BOOLEAN
PeachDpPublished(const PEACH_DP *dp)
{
    return dp && dp->Published;
}

static ULONG
RxAddress(const PEACH_DMA *Slabs, ULONG Index)
{
    const PEACH_DMA *slab = &Slabs[Index / RxSlabBuffers];

    return slab->Logical.LowPart + (Index % RxSlabBuffers) * RxBufferBytes;
}

static VOID
SetRxToken(PEACH_DP *dp, ULONG Cookie, ULONG Address)
{
    ULONG page = Cookie / 512;
    PUCHAR sptSlab = dp->SptSlabs[page / DpSptSlabPages].Va;
    ULONGLONG *spt = (ULONGLONG *)(sptSlab + (page % DpSptSlabPages) * PAGE_SIZE);

    // The converter copies this opaque token into the completion descriptor.
    // Reaping validates both the cookie and the token against our own pool.
    spt[Cookie % 512] = Address;
}

static VOID
SetRefill(PEACH_DP *dp, ULONG Index, ULONG Cookie)
{
    ULONG slot = dp->RxHead, address = RxAddress(dp->RxData, Index);
    PULONG words = dp->RxLmac[RxRefill].Va;

    SetRxToken(dp, Cookie, address);
    words[2 * slot] = address;
    words[2 * slot + 1] = (Cookie << 12) | (RxRbm << 8);
    dp->RxCookies[Index] = (USHORT)Cookie;
    dp->RxHead = (slot + 1) % RxRefillEntries;
}

static NTSTATUS
AllocRxSlabs(PEACH_DP *dp, PEACH_DMA *Slabs, ULONG Count)
{
    ULONG i;

    for (i = 0; i < Count; ++i) {
        NTSTATUS status;
        if (PeachMhiStopped(dp->Device))
            return STATUS_CANCELLED;
        status = PeachAllocateDma(dp->Device, &Slabs[i], RxSlabBuffers * RxBufferBytes);
        if (!NT_SUCCESS(status))
            return status;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
PeachDpRxPrepare(PEACH_DP *dp, PEACH_HTT_RX_RING *Rings)
{
    NTSTATUS status;
    ULONG i;
    volatile ULONG *writePtr;

    if (!dp || dp->RxWrp.Va || PeachMhiStopped(dp->Device))
        return STATUS_DEVICE_NOT_READY;
    dp->RxDiag[RxDiagDma].Id = LmacRings[RxError].HostId;
    dp->RxDiag[RxDiagWbm].Id = DpRingSpecs[DpRingRxRel].RingId;
    dp->RxDiag[RxDiagExcept].Id = DpRingSpecs[DpRingReoExcept].RingId;
    for (i = 0; i < 8; ++i)
        dp->RxDiag[RxDiagReo0 + i].Id = DpRingSpecs[DpRingReoDst0 + i].RingId;
    for (i = 0; i < 2; ++i)
        dp->RxDiag[RxDiagMon0 + i].Id = LmacRings[RxMonitor0 + i].HostId;
    status = PeachAllocateDma(dp->Device, &dp->RxWrp, PAGE_SIZE);
    for (i = 0; NT_SUCCESS(status) && i < PEACH_HTT_RX_RINGS; ++i) {
        PEACH_HTT_RX_RING ring = LmacRings[i];
        ULONG wr = dp->RxWrp.Logical.LowPart + (ring.HostId - RxLmacBase) * sizeof(ULONG);
        ULONG rd = dp->Rdp.Logical.LowPart + ring.HostId * sizeof(ULONG);

        status = PeachAllocateDma(dp->Device, &dp->RxLmac[i], ring.Entries * ring.EntryWords * sizeof(ULONG));
        if (!NT_SUCCESS(status))
            return status;
        ring.Base = dp->RxLmac[i].Logical.LowPart;
        ring.Head = ring.Type ? wr : rd;
        ring.Tail = ring.Type ? rd : wr;
        Rings[i] = ring;
    }
    if (NT_SUCCESS(status))
        status = AllocRxSlabs(dp, dp->RxData, RxDataSlabs);
    if (NT_SUCCESS(status))
        status = AllocRxSlabs(dp, dp->RxMon, RxMonSlabs);
    if (!NT_SUCCESS(status))
        return status;

    for (i = 0; i < RxBuffers; ++i)
        SetRefill(dp, i, i + 1);
    for (i = 0; i < 2; ++i) {
        ULONG j, id = RxMonitor0 + i;
        PULONG words = dp->RxLmac[id].Va;

        for (j = 0; j < RxMonitorBuffers; ++j) {
            ULONG index = i * RxMonitorBuffers + j;
            ULONG cookie = 2 * RxBuffers + 1 + index;
            ULONG address = RxAddress(dp->RxMon, index);

            SetRxToken(dp, cookie, address);
            words[2 * j] = address;
            words[2 * j + 1] = (cookie << 12) | (RxRbm << 8);
        }
    }
    writePtr = dp->RxWrp.Va;
    KeMemoryBarrier();
    writePtr[0] = RxBuffers * 2;
    writePtr[LmacRings[RxMonitor0].HostId - RxLmacBase] = RxMonitorBuffers * 2;
    writePtr[LmacRings[RxMonitor1].HostId - RxLmacBase] = RxMonitorBuffers * 2;
    dp->RxMonHead[0] = dp->RxMonHead[1] = RxMonitorBuffers;
    dp->RxStats.RefillPosted = RxBuffers;
    dp->RxStats.MonitorPosted = 2 * RxMonitorBuffers;
    return STATUS_SUCCESS;
}

VOID
PeachDpRxPublish(PEACH_DP *dp)
{
    dp->RxPublished = TRUE;
    dp->Device->Bhi.Retained = TRUE;
    KeMemoryBarrier();
}

static VOID
CountRxTag(PEACH_RX_DIAG *Diag, ULONG Header)
{
    ULONG tag = (Header >> 1) & 0x1ff, i;

    if (!tag)
        return;
    for (i = 0; i < PEACH_RX_DIAG_TAGS; ++i) {
        if (!Diag->Tags[i].Count || Diag->Tags[i].Tag == tag) {
            Diag->Tags[i].Tag = tag;
            ++Diag->Tags[i].Count;
            return;
        }
    }
    ++Diag->TagsDropped;
}

static ULONG
RxFrequency(ULONG Phy)
{
    ULONG center = Phy >> 16, channel = Phy & 0xff, freq = 0;

    if (center >= 5925 && center <= 7125)
        return center;
    if (channel >= 1 && channel <= 14)
        freq = channel == 14 ? 2484 : 2407 + 5 * channel;
    else if (channel >= 36 && channel <= 177)
        freq = 5000 + 5 * channel;
    if (!freq && ((center >= 2412 && center <= 2472 && (center - 2407) % 5 == 0) ||
        center == 2484 || (center >= 5180 && center <= 5885 && center % 5 == 0)))
        freq = center;
    return freq;
}

static ULONG
RxFrameControl(const UCHAR *Frame)
{
    return Frame[0] | ((ULONG)Frame[1] << 8);
}

static VOID
DecodeRxBuffer(PEACH_DP *dp, const ULONG *Rx, PEACH_RX_DIAG *Diag, BOOLEAN Deliver,
               PEACH_DP_MGMT Mgmt, PVOID Context)
{
    const UCHAR *data = (const UCHAR *)Rx;
    ULONG msdu = Rx[0], mpdu = Rx[PeachRxMpduOffset / 4], header = Rx[PeachRxHeaderOffset / 4];
    ULONG frameControl = MAXULONG, headerAvail = 0, bodyAvail, payload, length, fcs, snr, type, tag;
    const UCHAR *body, *snapshot = data + PeachRxHeaderOffset + RxHeaderPrefix;

    CountRxTag(Diag, msdu);
    CountRxTag(Diag, mpdu);
    CountRxTag(Diag, header);
    if (((msdu >> 1) & 0x1ff) != RxTagMsduEnd ||
        (((msdu >> 10) & 0xffff) < QccRxDone &&
         !(((msdu >> 10) & 0xffff) == 0 && ((mpdu >> 1) & 0x1ff) == RxTagMpdu &&
           ((header >> 1) & 0x1ff) == RxTagHeader))) {
        ++Diag->NoDescriptor;
        return;
    }
    if (!(Rx[QccRxDone / 4] & 0x80000000UL)) {
        ++Diag->Incomplete;
        return;
    }
    if (dp->RxLastCount < 4) { // owner 0.19.0.3: raw descriptor words (no payload)
        ULONG *l = dp->RxLast[dp->RxLastCount++];
        l[0] = msdu; l[1] = mpdu; l[2] = Rx[QccRxError / 4]; l[3] = Rx[QccRxDecap / 4];
        l[4] = Rx[QccRxLength / 4]; l[5] = Rx[QccRxPaddingWord / 4]; l[6] = Rx[(PeachRxMpduOffset + 48) / 4];
        l[7] = Rx[(PeachRxMpduOffset + 60) / 4];
    }
    if (((Rx[QccRxDecap / 4] >> 8) & 3) >= 2) {
        // owner 0.19.0.3: Ethernet II / 802.3 decap is only ever applied to data MSDUs (STA vdev sets RX decap 2);
        // the old path read the destination MAC as frame control and counted them as management.
        payload = PeachRxPayloadOffset + ((Rx[QccRxPaddingWord / 4] >> 26) & 3);
        body = data + payload;
        bodyAvail = RxBufferBytes - payload;
        length = Rx[QccRxLength / 4] & 0x3fff;
        tag = Rx[PeachRxPayloadOffset / 4];
        if (payload == PeachRxPayloadOffset && ((tag >> 1) & 0x1ff) == RxTagPacket &&
            ((tag >> 10) & 0xffff) >= length && length && ((tag >> 10) & 0xffff) <= bodyAvail - 4) {
            body += 4;
            bodyAvail -= 4;
        }
        ++Diag->Data;
        if (Deliver && dp->DataRx && length >= 14 && length <= bodyAvail) {
            ++Diag->Delivered;
            dp->DataRx(Context, body, length, (Rx[QccRxDecap / 4] >> 8) & 3);
        }
        return;
    }
    if (((mpdu >> 1) & 0x1ff) == RxTagMpdu && ((mpdu >> 10) & 0xffff) >= 58 &&
        (Rx[(PeachRxMpduOffset + 48) / 4] & 1))
        frameControl = RxFrameControl(data + PeachRxMpduOffset + 60);
    if (((header >> 1) & 0x1ff) == RxTagHeader && ((header >> 10) & 0xffff) >= 14) {
        headerAvail = min((header >> 10 & 0xffff) - 12, (ULONG)RxHeaderMax);
        if (frameControl == MAXULONG)
            frameControl = RxFrameControl(snapshot);
    }

    payload = PeachRxPayloadOffset + ((Rx[QccRxPaddingWord / 4] >> 26) & 3);
    body = data + payload;
    bodyAvail = RxBufferBytes - payload;
    length = Rx[QccRxLength / 4] & 0x3fff;
    tag = Rx[PeachRxPayloadOffset / 4];
    if (payload == PeachRxPayloadOffset && ((tag >> 1) & 0x1ff) == RxTagPacket &&
        ((tag >> 10) & 0xffff) >= length && length && ((tag >> 10) & 0xffff) <= bodyAvail - 4) {
        CountRxTag(Diag, tag);
        body += 4;
        bodyAvail -= 4;
    }
    fcs = ((Rx[QccRxDecap / 4] >> 8) & 3) == 0 ? 4 : 0;
    if (frameControl == MAXULONG && (Rx[QccRxError / 4] & 0x300))
        type = (Rx[QccRxError / 4] & 0x100) ? 0 : 1;
    else {
        if (frameControl == MAXULONG && ((Rx[QccRxDecap / 4] >> 8) & 3) <= 1 &&
            length >= 2 + fcs && length <= bodyAvail)
            frameControl = RxFrameControl(body);
        if (frameControl == MAXULONG || (frameControl & 3) || (frameControl & 0xc) == 0xc) {
            ++Diag->NoHeader;
            return;
        }
        type = (frameControl >> 2) & 3;
    }
    if (type == 1) {
        ++Diag->Control;
        return;
    }
    if (type == 2) {
        ++Diag->Data;
        if (Deliver && dp->DataRx && length > fcs && length <= bodyAvail &&
            !(Rx[QccRxError / 4] & 0xec039000UL))
            dp->DataRx(Context, body, length - fcs, (Rx[QccRxDecap / 4] >> 8) & 3);
        return;
    }
    ++Diag->Management;
    if (!Deliver) {
        ++Diag->SourceBlocked;
        return;
    }
    // FCS, MPDU/MSDU length, overflow and fragmented-buffer failures.
    if (Rx[QccRxError / 4] & 0x8c030000UL) {
        ++Diag->Integrity;
        return;
    }
    if (frameControl == MAXULONG && length >= 2 + fcs && length <= bodyAvail)
        frameControl = RxFrameControl(body);
    if ((frameControl & 0xff) != 0x80 && (frameControl & 0xff) != 0x50) {
        ++Diag->OtherMgmt;
        return;
    }
    if (length < 36 + fcs || length > bodyAvail || RxFrameControl(body) != frameControl) {
        if (length < 36 + fcs || length - fcs > headerAvail || RxFrameControl(snapshot) != frameControl) {
            ++Diag->NoBody;
            return;
        }
        body = snapshot;
    }
    snr = Rx[QccRxRssi / 4] & 0xff;
    ++Diag->Delivered;
    ++dp->RxStats.DpMgmt;
    Mgmt(Context, body, length - fcs, RxFrequency(Rx[QccRxFrequency / 4]),
         snr < 95 ? (LONG)snr - 95 : -128);
}

// RXDMA supplies the actual frame offset in rx_msdu_ext_desc and the length
// in rx_msdu_desc. Accept this independent layout only for a complete raw
// management MPDU with a valid on-air FCS. No search through buffer contents.
static BOOLEAN
DecodeRxLink(PEACH_DP *dp, const ULONG *rx, ULONG info, ULONG ext,
             PEACH_RX_DIAG *diag, PEACH_DP_MGMT mgmt, PVOID context)
{
    ULONG offset = (ext >> 15) & 0xfff, size = (info >> 3) & 0x3fff;
    const UCHAR *frame;
    ULONG crc = MAXULONG, expected, i, bit;
    if ((info & 7) != 3 || (info & ((3UL << 29) | (1UL << 17))))
        return FALSE;
    ++dp->RxLinkLayout[0];
    if (size < 40 || offset > RxBufferBytes || size > RxBufferBytes - offset)
        return FALSE;
    frame = (const UCHAR *)rx + offset;
    if ((frame[0] != 0x80 && frame[0] != 0x50) || (frame[1] & 0x47))
        return FALSE;
    ++dp->RxLinkLayout[1];
    for (i = 0; i < size - 4; ++i) {
        crc ^= frame[i];
        for (bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320UL : 0);
    }
    RtlCopyMemory(&expected, frame + size - 4, sizeof(expected));
    if (~crc != expected) {
        ++dp->RxLinkLayout[2];
        return FALSE;
    }
    ++dp->RxLinkLayout[3];
    ++diag->Management;
    ++diag->Delivered;
    ++dp->RxStats.DpMgmt;
    mgmt(context, frame, size - 4, 0, -128);
    return TRUE;
}

static VOID
ReapRxBuffer(PEACH_DP *dp, ULONG Cookie, ULONG Address, BOOLEAN CheckToken, ULONG Token, ULONG Hi,
             PEACH_RX_DIAG *Diag, BOOLEAN Deliver, ULONG LinkInfo, ULONG LinkExt,
             PEACH_DP_MGMT Mgmt, PVOID Context)
{
    ULONG index, taken;
    const ULONG *rx;

    if (!Cookie || Cookie > 2 * RxBuffers) {
        ++dp->RxStats.Unmatched;
        return;
    }
    index = (Cookie - 1) % RxBuffers;
    if (dp->RxCookies[index] != Cookie || Address != RxAddress(dp->RxData, index) ||
        (CheckToken && (Token != Address || Hi))) {
        ++dp->RxStats.Unmatched;
        return;
    }
    dp->RxCookies[index] = 0;
    ++dp->RxStats.Returned;
    ++Diag->Returned;
    taken = (dp->RxPendingRead + dp->RxPendingUsed) % RxBuffers;
    dp->RxPending[taken] = (USHORT)Cookie;
    ++dp->RxPendingUsed;
    rx = (const ULONG *)((const UCHAR *)dp->RxData[index / RxSlabBuffers].Va +
                         (index % RxSlabBuffers) * RxBufferBytes);
    if (!(Diag == &dp->RxDiag[RxDiagDma] && Deliver &&
          DecodeRxLink(dp, rx, LinkInfo, LinkExt, Diag, Mgmt, Context)))
        DecodeRxBuffer(dp, rx, Diag, Deliver, Mgmt, Context);
    RtlZeroMemory((PVOID)rx, RxBufferBytes);
}

static NTSTATUS
PollMonitor(PEACH_DP *dp, ULONG Index, ULONG Tail)
{
    const PEACH_HTT_RX_RING *ring = &LmacRings[RxMonitor0 + Index];
    ULONG *slots = dp->RxLmac[RxMonitor0 + Index].Va;
    volatile ULONG *writePtr = dp->RxWrp.Va;
    ULONG head = dp->RxMonHead[Index], cursor = dp->RxMonReap[Index], count = 0;
    PEACH_RX_DIAG *diag = &dp->RxDiag[RxDiagMon0 + Index];

    while (cursor != Tail && count < RxReapBudget) {
        ULONG address = slots[2 * cursor], cookie = slots[2 * cursor + 1] >> 12;
        ULONG first = 2 * RxBuffers + 1 + Index * RxMonitorBuffers;
        ULONG index;
        volatile ULONG *buffer;

        if (cookie < first || cookie >= first + RxMonitorBuffers) {
            ++dp->RxStats.InvalidPointers;
            return STATUS_DEVICE_PROTOCOL_ERROR;
        }
        index = cookie - (2 * RxBuffers + 1);
        if (address != RxAddress(dp->RxMon, index)) {
            ++dp->RxStats.InvalidPointers;
            return STATUS_DEVICE_PROTOCOL_ERROR;
        }
        buffer = (volatile ULONG *)((PUCHAR)dp->RxMon[index / RxSlabBuffers].Va +
                                   (index % RxSlabBuffers) * RxBufferBytes);
        if (((buffer[0] >> 1) & 0x1ff) != RxStatusDoneTag) {
            ++dp->RxStats.MonitorWaits;
            break; // Hardware can advance its tail before writing DONE.
        }
        KeMemoryBarrier();
        ++diag->Returned;
        // The QCC2072 monitor status stream has aligned 32-bit TLV headers.
        // Status buffers provide metadata only in this configuration.
        for (ULONG offset = 0; offset + 4 <= RxBufferBytes;) {
            ULONG header = buffer[offset / 4], bytes = (header >> 10) & 0xffff;

            if (!header)
                break;
            CountRxTag(diag, header);
            if (bytes > RxBufferBytes - 4 - offset)
                break;
            offset += 4 + ((bytes + 3) & ~3UL);
        }
        RtlZeroMemory((PVOID)buffer, RxBufferBytes);
        slots[2 * head] = address;
        slots[2 * head + 1] = (cookie << 12) | (RxRbm << 8);
        head = (head + 1) % ring->Entries;
        cursor = (cursor + 1) % ring->Entries;
        ++count;
    }
    if (count) {
        dp->RxMonHead[Index] = head;
        dp->RxMonReap[Index] = cursor;
        dp->RxStats.MonitorReposted += count;
        KeMemoryBarrier();
        writePtr[ring->HostId - RxLmacBase] = 2 * head;
    }
    return STATUS_SUCCESS;
}

static const ULONG *
RxLink(PEACH_DP *dp, ULONG Address, ULONG Info)
{
    ULONG cookie = Info >> 12, bank = cookie & 7, ordinal = cookie >> DpLinkDescShift;
    ULONG base = dp->LinkBanks[bank].Logical.LowPart;
    ULONG pad = (0UL - base) & (DpLinkDescAlign - 1);
    ULONG index;
    const ULONG *link;

    if ((Info & 0xfff) != (DpRbmDev0IdleDesc << 8) || !dp->LinkBanks[bank].Va ||
        ordinal <= DpLinkDescStart || ordinal > DpLinkDescStart + DpLinkDescPerBank)
        return NULL;
    if (bank == DpLinkDescBanks - 1 && ordinal == DpLinkDescStart + DpLinkDescPerBank)
        return NULL;
    index = DpLinkDescStart + DpLinkDescPerBank - ordinal - (bank == DpLinkDescBanks - 1);
    if (Address != base + pad + index * DpLinkDescSize)
        return NULL;
    link = (const ULONG *)((const UCHAR *)dp->LinkBanks[bank].Va + pad + index * DpLinkDescSize);
    return ((link[0] >> 4) & 0xf) == RxLinkHeaderType ? link : NULL;
}

static NTSTATUS
ReapLinks(PEACH_DP *dp, const ULONG *Entry, PEACH_RX_DIAG *Diag, BOOLEAN Deliver,
          PEACH_DP_MGMT Mgmt, PVOID Context)
{
    const PEACH_DP_RING_SPEC *ring = &DpRingSpecs[DpRingSw2WbmRel];
    const ULONG *links[RxMaxLinks];
    const ULONG *pair = Entry;
    ULONG address[RxMaxLinks], info[RxMaxLinks], count = 0, i, j;
    ULONG head = dp->RxLinkHead, *out = dp->Rings[DpRingSw2WbmRel].Va;
    volatile ULONG *rdp = dp->Rdp.Va;
    ULONG words = rdp[ring->RingId], tail, available;

    KeMemoryBarrier();
    if (words >= ring->Entries * ring->EntryWords || words % ring->EntryWords) {
        ++dp->RxStats.InvalidPointers;
        dp->RxStats.LastPointer = words;
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    tail = words / ring->EntryWords;
    available = (tail + ring->Entries - head - 1) % ring->Entries;
    while (pair[0] || pair[1]) {
        if (count == RxMaxLinks)
            goto invalid;
        for (i = 0; i < count; ++i)
            if (address[i] == pair[0])
                goto invalid;
        address[count] = pair[0];
        info[count] = pair[1];
        links[count] = RxLink(dp, pair[0], pair[1]);
        if (!links[count])
            goto invalid;
        pair = links[count++] + 1;
    }
    if (!count)
        goto invalid;
    if (count > available) {
        ++dp->RxStats.LinkReleaseFull;
        return STATUS_DEVICE_BUSY;
    }
    for (i = 0; i < count; ++i) {
        ULONG *release = out + head * ring->EntryWords;

        for (j = 0; j < 6; ++j) {
            const ULONG *buf = links[i] + 8 + 4 * j;

            if (!buf[0] && !buf[1])
                break;
            if (!(buf[1] & 0xff))
                ReapRxBuffer(dp, buf[1] >> 12, buf[0], FALSE, 0, 0,
                             Diag, Deliver && !(buf[2] & (4 | (1UL << 17))), buf[2], buf[3], Mgmt, Context);
        }
        RtlZeroMemory(release, ring->EntryWords * sizeof(ULONG));
        release[0] = address[i];
        release[1] = info[i];
        release[2] = RxWbmPutIdle;
        head = (head + 1) % ring->Entries;
    }
    KeMemoryBarrier();
    dp->RxLinkHead = head;
    dp->RxStats.LinkReturned += count;
    return WriteAbs(dp, ring->R2Base, head * ring->EntryWords, NULL);

invalid:
    ++dp->RxStats.LinkRejected;
    return STATUS_SUCCESS;
}

static NTSTATUS
PollHostRing(PEACH_DP *dp, ULONG RingIndex, PEACH_DP_MGMT Mgmt, PVOID Context)
{
    const PEACH_DP_RING_SPEC *ring = &DpRingSpecs[RingIndex];
    volatile ULONG *readPtr = dp->Rdp.Va;
    const ULONG *descriptors = dp->Rings[RingIndex].Va;
    ULONG words = readPtr[ring->RingId], head, n = 0;
    ULONG cursor = dp->DpConsumer[RingIndex];
    PEACH_RX_DIAG *diag = &dp->RxDiag[RingIndex == DpRingRxRel ? RxDiagWbm :
        RingIndex == DpRingReoExcept ? RxDiagExcept : RxDiagReo0 + RingIndex - DpRingReoDst0];

    KeMemoryBarrier();
    if (words >= ring->Entries * ring->EntryWords || words % ring->EntryWords) {
        dp->RxStats.LastPointer = words;
        ++dp->RxStats.InvalidPointers;
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    head = words / ring->EntryWords;
    if ((head + ring->Entries - cursor) % ring->Entries == ring->Entries - 1)
        ++dp->RxStats.NearFull;
    while (cursor != head && n < RxReapBudget) {
        const ULONG *desc = descriptors + cursor * ring->EntryWords;
        if (RingIndex == DpRingRxRel) {
            ULONG info = desc[2], source = info & 7;

            ++dp->RxStats.WbmCompleted;
            if (dp->WbmLastCount < 4)
                RtlCopyMemory(dp->WbmLast[dp->WbmLastCount++], desc, 8 * sizeof(ULONG));
            if ((source == 1 || source == 2) && !(info & 0x800001c0UL)) {
                // owner 0.19.0.11: WBM release has info0 before the mpdu/peer words, so the
                // msdu info (continuation bit 2) is desc[5]; desc[4] is peer metadata.
                if (info & 0x10000)
                    ReapRxBuffer(dp, (desc[7] >> 8) & 0xfffff, desc[6], TRUE, desc[0], desc[1],
                                 diag, !(desc[5] & 4), 0, 0, Mgmt, Context);
                else if (!(desc[1] & 0xff))
                    ReapRxBuffer(dp, desc[1] >> 12, desc[0], FALSE, 0, 0,
                                 diag, !(desc[5] & 4), 0, 0, Mgmt, Context);
            }
        } else {
            if (desc[7] & 1) {
                NTSTATUS status = ReapLinks(dp, desc, diag, RingIndex != DpRingReoExcept, Mgmt, Context);

                if (status == STATUS_DEVICE_BUSY)
                    break;
                if (!NT_SUCCESS(status))
                    return status;
            } else if (!(desc[1] & 0xff)) {
                ReapRxBuffer(dp, desc[1] >> 12, desc[0], FALSE, 0, 0,
                             diag, !(desc[4] & 4), 0, 0, Mgmt, Context);
            }
            ++dp->RxStats.ReoCompleted;
        }
        cursor = (cursor + 1) % ring->Entries;
        ++n;
    }
    if (!n)
        return STATUS_SUCCESS;
    dp->DpConsumer[RingIndex] = cursor;
    KeMemoryBarrier();
    return WriteAbs(dp, ring->R2Base + DpRingTpOffset, cursor * ring->EntryWords, NULL);
}

// WCN7850-class TCL0 returns to WBM2SW0. A single outstanding
// Ethernet MSDU uses an SPT page outside the Rx cookie range.
enum { StaBank = 0, StaCookieBase = 279 * 512, StaTclBank = 0x00a4408c, StaTxSlots = 128, StaTxSlotBytes = 2048 };
C_ASSERT(StaTxSlots <= 128 && StaTxSlotBytes >= 1536);
C_ASSERT(StaCookieBase + 512 <= DpSptPages * 512 && StaCookieBase > 2 * RxBuffers);

VOID
PeachDpSetDataRx(PEACH_DP *dp, VOID (*Receive)(PVOID, const UCHAR *, ULONG, ULONG))
{
    if (dp)
        dp->DataRx = Receive;
}

NTSTATUS
PeachDpTxState(const PEACH_DP *dp)
{
    return dp->StaTxBusy[dp->StaTxLastSlot] ? STATUS_PENDING : dp->StaTxSlotStatus[dp->StaTxLastSlot];
}

VOID
PeachDpTxCounters(const PEACH_DP *dp, ULONG Out[36])
{
    Out[0] = dp->StaTxOk;
    Out[1] = dp->StaTxFail;
    Out[2] = dp->StaTxInflightMax;
    Out[3] = dp->StaTxUsed;
    RtlCopyMemory(Out + 4, dp->StaTxReason, sizeof(dp->StaTxReason));
}

NTSTATUS
PeachDpTxEthernet(PEACH_DP *dp, ULONG vdev, const UCHAR *data, ULONG bytes)
{
    const PEACH_DP_RING_SPEC *ring = &DpRingSpecs[DpRingTclData0];
    const volatile ULONG *ptr = dp->Rdp.Va;
    ULONG next = (dp->StaTxHead + 1) % ring->Entries, tail, *desc, bank, slot, cookie, address, i;
    // owner 0.19.0.5: bits 8..11 of vdev = HAL encrypt type (0 -> OPEN=7). Field 0 is WEP-40, which dropped M2.
    ULONG encrypt = (vdev >> 8) & 15 ? (vdev >> 8) & 15 : 7;
    NTSTATUS status = STATUS_SUCCESS;
    vdev &= 0xff;
    if (!dp->RxPublished || PeachMhiStopped(dp->Device) || bytes < 14 || bytes > StaTxSlotBytes)
        return STATUS_DEVICE_NOT_READY;
    // owner 0.20.0.10: up to StaTxSlots frames in flight, one fixed cookie per slot (the old free-running
    // cookie ran out after 511 frames and every later TX returned BUSY).
    if (dp->StaTx.Va && dp->StaTxUsed >= dp->StaTxCount)
        return STATUS_DEVICE_BUSY;
    KeMemoryBarrier();
    tail = ptr[ring->RingId];
    if (tail >= ring->Entries * ring->EntryWords || tail % ring->EntryWords)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    if (next == tail / ring->EntryWords)
        return STATUS_DEVICE_BUSY;
    if (!dp->StaTx.Va) {
        // one contiguous block; take less if memory is too scattered for 256 KB
        for (dp->StaTxCount = StaTxSlots; ; dp->StaTxCount /= 2) {
            status = PeachAllocateDma(dp->Device, &dp->StaTx, dp->StaTxCount * StaTxSlotBytes);
            if (NT_SUCCESS(status) || dp->StaTxCount <= 16)
                break;
        }
        if (!NT_SUCCESS(status))
            return status;
        dp->StaTxNext = 0;
        for (i = 0; i < dp->StaTxCount; ++i)
            SetRxToken(dp, StaCookieBase + i, dp->StaTx.Logical.LowPart + i * StaTxSlotBytes);
        dp->StaTxBank = 0;
    }
    status = EnterWindowed(dp);
    if (!NT_SUCCESS(status))
        return status;
    // Ethernet encap, address search for the STA's BSS, vdev ID check.
    bank = (2UL << 1) | (encrypt << 3) | (1UL << 9) | (1UL << 11) | (1UL << 14);
    if (bank != dp->StaTxBank) {
        status = WriteAbs(dp, StaTclBank + 4 * StaBank, bank, NULL);
        if (NT_SUCCESS(status)) {
            ULONG check;
            status = ReadAbs(dp, StaTclBank + 4 * StaBank, &check, NULL);
            if (NT_SUCCESS(status) && check != bank)
                status = STATUS_DEVICE_CONFIGURATION_ERROR;
        }
        if (!NT_SUCCESS(status)) {
            dp->StaTxBank = 0;
            LeaveWindowed(dp);
            return status;
        }
        dp->StaTxBank = bank;
    }
    slot = dp->StaTxNext % dp->StaTxCount;
    for (i = 0; i < dp->StaTxCount && dp->StaTxBusy[slot]; ++i)
        slot = (slot + 1) % dp->StaTxCount;
    if (dp->StaTxBusy[slot]) {
        LeaveWindowed(dp);
        return STATUS_DEVICE_BUSY;
    }
    dp->StaTxNext = slot + 1;
    cookie = StaCookieBase + slot;
    address = dp->StaTx.Logical.LowPart + slot * StaTxSlotBytes;
    RtlCopyMemory((PUCHAR)dp->StaTx.Va + slot * StaTxSlotBytes, data, bytes);
    desc = (ULONG *)dp->Rings[DpRingTclData0].Va + dp->StaTxHead * ring->EntryWords;
    RtlZeroMemory(desc, ring->EntryWords * sizeof(*desc));
    desc[0] = address;
    desc[1] = (cookie << 12) | (5UL << 8);
    desc[2] = StaBank << 2;
    desc[3] = (1 | (vdev << 3)) << 16;
    desc[4] = bytes;
    desc[5] = (vdev << 24) | 1; // override TID to BE
    dp->StaTxMulticast[slot] = (data[0] & 1) != 0;
    dp->StaTxSlotStatus[slot] = STATUS_PENDING;
    dp->StaTxBusy[slot] = TRUE;
    dp->StaTxLastSlot = slot;
    if (++dp->StaTxUsed > dp->StaTxInflightMax)
        dp->StaTxInflightMax = dp->StaTxUsed;
    dp->StaTxHead = next;
    KeMemoryBarrier();
    status = WriteAbs(dp, ring->R2Base, next * ring->EntryWords, NULL);
    LeaveWindowed(dp);
    return status;
}

static NTSTATUS
PollStaTx(PEACH_DP *dp)
{
    const PEACH_DP_RING_SPEC *ring = &DpRingSpecs[DpRingTxComp0];
    const volatile ULONG *ptr = dp->Rdp.Va;
    const ULONG *slots = dp->Rings[DpRingTxComp0].Va;
    ULONG count = 0, tail = dp->DpConsumer[DpRingTxComp0], head = ptr[ring->RingId];

    KeMemoryBarrier();
    if (head >= ring->Entries * ring->EntryWords || head % ring->EntryWords)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    head /= ring->EntryWords;
    while (tail != head && count++ < RxReapBudget) {
        const ULONG *release = slots + tail * ring->EntryWords;
        ULONG info = release[2], cookie = ((info >> 18) & 0xfff) | ((release[7] >> 20 & 0xff) << 12);
        ULONG offset = release[0] - dp->StaTx.Logical.LowPart, slot = offset / StaTxSlotBytes;
        // owner 0.20.0.1: keep the first 4 completions that are not FW/TQM status OK
        if (dp->TxLastCount < 4 && !(((info & 7) == 3 || (info & 7) == 0) && !((info >> 13) & 15)))
            RtlCopyMemory(dp->TxLast[dp->TxLastCount++], release, 8 * sizeof(ULONG));
        if (!(info & 0x80000000UL) && offset < dp->StaTxCount * StaTxSlotBytes && !(offset % StaTxSlotBytes) &&
            dp->StaTxBusy[slot] &&
            ((info & 0x40000000UL) ? (!release[1] && cookie == StaCookieBase + slot) :
                                     ((release[1] >> 12) == StaCookieBase + slot))) {
            ULONG reason = (info >> 13) & 15, source = info & 7;
            // owner 0.19.0.5: source 3 = FW release, bits 13..16 = HTT status (0 OK), as ath12k htt_tx_complete.
            NTSTATUS st = (source == 0 && (reason == 0 ||
                (reason == 2 && dp->StaTxMulticast[slot] && ((release[3] >> 24) & 0x7f)))) ||
                (source == 3 && reason == 0) ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR;
            dp->StaTxSlotStatus[slot] = st;
            dp->StaTxBusy[slot] = FALSE;
            --dp->StaTxUsed;
            if (NT_SUCCESS(st)) {
                ++dp->StaTxOk;
            } else {
                ++dp->StaTxFail;
                if (source == 0 || source == 3)
                    ++dp->StaTxReason[source == 3][reason];
            }
            dp->StaTxStatus = st;
            dp->StaTxLastInfo = info;
            dp->StaTxLastW3 = release[3];
        }
        tail = (tail + 1) % ring->Entries;
    }
    if (tail == dp->DpConsumer[DpRingTxComp0])
        return STATUS_SUCCESS;
    dp->DpConsumer[DpRingTxComp0] = tail;
    return WriteAbs(dp, ring->R2Base + sizeof(ULONG), tail * ring->EntryWords, NULL);
}

static NTSTATUS
PollRxErrors(PEACH_DP *dp, ULONG Head, PEACH_DP_MGMT Mgmt, PVOID Context)
{
    const PEACH_HTT_RX_RING *ring = &LmacRings[RxError];
    const ULONG *descriptors = dp->RxLmac[RxError].Va;
    volatile ULONG *writePtr = dp->RxWrp.Va;
    ULONG cursor = dp->RxCursor[RxError], count = 0;

    if ((Head + ring->Entries - cursor) % ring->Entries == ring->Entries - 1)
        ++dp->RxStats.NearFull;
    while (cursor != Head && count < RxReapBudget) {
        const ULONG *entry = descriptors + cursor * ring->EntryWords;
        ULONG push = entry[6] & 3, error = (entry[6] >> 2) & 31;
        // Routing pushes can carry complete frames. Lookup/time-out errors
        // can also carry them. Flush and on-air integrity failures cannot.
        BOOLEAN deliver = push == 1 || (push == 0 && error >= 10 && error <= 12);
        NTSTATUS status = ReapLinks(dp, entry, &dp->RxDiag[RxDiagDma], deliver, Mgmt, Context);

        if (status == STATUS_DEVICE_BUSY)
            break;
        if (!NT_SUCCESS(status))
            return status;
        ++dp->RxReasons[push];
        if (push == 0)
            ++dp->RxReasons[4 + error];
        cursor = (cursor + 1) % ring->Entries;
        ++count;
    }
    if (count) {
        dp->RxStats.RxdmaErrors += count;
        dp->RxCursor[RxError] = cursor;
        KeMemoryBarrier();
        writePtr[ring->HostId - RxLmacBase] = cursor * ring->EntryWords;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
PeachDpRxPoll(PEACH_DP *dp, PEACH_DP_MGMT Mgmt, PVOID Context)
{
    volatile ULONG *readPtr, *writePtr;
    ULONG i, delta, tail = 0, errorHead = 0, startHead;
    NTSTATUS status;

    if (!dp || !dp->RxPublished)
        return STATUS_SUCCESS;
    if (PeachMhiStopped(dp->Device))
        return STATUS_CANCELLED;
    readPtr = dp->Rdp.Va;
    writePtr = dp->RxWrp.Va;
    for (i = 0; i < PEACH_HTT_RX_RINGS; ++i) {
        const PEACH_HTT_RX_RING *ring = &LmacRings[i];
        ULONG words = readPtr[ring->HostId], slot;

        KeMemoryBarrier();
        if (words >= ring->Entries * ring->EntryWords || words % ring->EntryWords) {
            dp->RxStats.LastPointer = words;
            ++dp->RxStats.InvalidPointers;
            return STATUS_DEVICE_PROTOCOL_ERROR;
        }
        slot = words / ring->EntryWords;
        if (i == RxError) {
            errorHead = slot;
            continue;
        }
        delta = (slot + ring->Entries - dp->RxCursor[i]) % ring->Entries;
        dp->RxCursor[i] = slot;
        if (i == RxRefill) {
            tail = slot;
            dp->RxStats.RefillTaken += delta;
        } else if (i >= RxMonitor0) {
            dp->RxStats.MonitorTaken += delta;
            status = PollMonitor(dp, i - RxMonitor0, slot);
            if (!NT_SUCCESS(status))
                return status;
        } else if (i == RxMac0 || i == RxMac1) {
            dp->RxStats.MacTaken[i - RxMac0] += delta;
        }
    }
    status = EnterWindowed(dp);
    if (!NT_SUCCESS(status))
        return status;
    if (dp->StaTx.Va)
        status = PollStaTx(dp);
    if (NT_SUCCESS(status))
        status = PollHostRing(dp, DpRingRxRel, Mgmt, Context);
    if (NT_SUCCESS(status))
        status = PollHostRing(dp, DpRingReoExcept, Mgmt, Context);
    for (i = DpRingReoDst0; NT_SUCCESS(status) && i <= DpRingReoDst7; ++i)
        status = PollHostRing(dp, i, Mgmt, Context);
    if (NT_SUCCESS(status))
        status = PollRxErrors(dp, errorHead, Mgmt, Context);
    LeaveWindowed(dp);
    if (!NT_SUCCESS(status))
        return status;
    startHead = dp->RxHead;
    while (dp->RxPendingUsed && (dp->RxHead + 1) % RxRefillEntries != tail) {
        ULONG old = dp->RxPending[dp->RxPendingRead];
        ULONG index = (old - 1) % RxBuffers;
        ULONG cookie = old <= RxBuffers ? old + RxBuffers : old - RxBuffers;

        SetRefill(dp, index, cookie);
        dp->RxPendingRead = (dp->RxPendingRead + 1) % RxBuffers;
        --dp->RxPendingUsed;
        ++dp->RxStats.Reposted;
    }
    if (dp->RxHead != startHead) {
        KeMemoryBarrier();
        writePtr[0] = dp->RxHead * 2;
    }
    if (tail == dp->RxHead && !dp->RxRefillEmpty)
        ++dp->RxStats.RefillEmpty;
    dp->RxRefillEmpty = tail == dp->RxHead;
    return STATUS_SUCCESS;
}

// owner 0.19.0.2: host ring consumer cursors (index = PEACH_DP_RING_INDEX: ..10 RxRel, 11 ReoExcept, 14..21 ReoDst0-7)
const ULONG *
PeachDpWbmLast(const PEACH_DP *dp, ULONG *Bytes)
{
    *Bytes = dp->WbmLastCount * sizeof(dp->WbmLast[0]);
    return &dp->WbmLast[0][0];
}

VOID
PeachDpLastTxWords(const PEACH_DP *dp, ULONG *Info, ULONG *Word3)
{
    *Info = dp->StaTxLastInfo;
    *Word3 = dp->StaTxLastW3;
}

const ULONG *
PeachDpTxLast(const PEACH_DP *dp, ULONG *Bytes)
{
    *Bytes = dp->TxLastCount * sizeof(dp->TxLast[0]);
    return &dp->TxLast[0][0];
}

const ULONG *
PeachDpRxLast(const PEACH_DP *dp, ULONG *Bytes)
{
    *Bytes = dp->RxLastCount * sizeof(dp->RxLast[0]);
    return &dp->RxLast[0][0];
}

const ULONG *
PeachDpRingCursors(const PEACH_DP *dp, ULONG *Count)
{
    *Count = DpRingCount;
    return dp->DpConsumer;
}

VOID
PeachDpRxStats(const PEACH_DP *dp, PEACH_HTT_RX_STATS *Stats)
{
    if (dp)
        *Stats = dp->RxStats;
    else
        RtlZeroMemory(Stats, sizeof(*Stats));
}

const PEACH_RX_DIAG *
PeachDpRxDiag(const PEACH_DP *dp)
{
    return dp->RxDiag;
}

const ULONG *
PeachDpRxReasons(const PEACH_DP *dp)
{
    return dp->RxReasons;
}

VOID
PeachDpCleanup(PEACH_DP *dp)
{
    ULONG i;

    if (!dp)
        return;
    if (!dp->StaTxUsed)
        PeachFreeDma(dp->Device, &dp->StaTx);
    if (!dp->RxPublished) {
        PeachFreeDma(dp->Device, &dp->RxWrp);
        for (i = 0; i < PEACH_HTT_RX_RINGS; ++i)
            PeachFreeDma(dp->Device, &dp->RxLmac[i]);
        for (i = 0; i < RxDataSlabs; ++i)
            PeachFreeDma(dp->Device, &dp->RxData[i]);
        for (i = 0; i < RxMonSlabs; ++i)
            PeachFreeDma(dp->Device, &dp->RxMon[i]);
    }
    if (dp->Published) {
        dp->Device->Bhi.Retained = TRUE;
    } else {
        PeachFreeDma(dp->Device, &dp->Rdp);
        for (i = 0; i < DpSptSlabCount; ++i)
            PeachFreeDma(dp->Device, &dp->SptSlabs[i]);
        PeachFreeDma(dp->Device, &dp->WbmIdleRing);
        for (i = 0; i < DpLinkDescBanks; ++i)
            PeachFreeDma(dp->Device, &dp->LinkBanks[i]);
        for (i = 0; i < DpRingCount; ++i)
            PeachFreeDma(dp->Device, &dp->Rings[i]);
    }
    ExFreePoolWithTag(dp, 'pdPN');
}

const ULONG *
PeachDpRxLinkLayout(const PEACH_DP *dp)
{
    return dp->RxLinkLayout;
}
