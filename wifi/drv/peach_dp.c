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
    RxLmacBase = 160, RxBufferBytes = 2048, RxBuffers = 2048, RxMonitorBuffers = 1023,
    RxSlabBuffers = 32, RxDataSlabs = RxBuffers / RxSlabBuffers,
    RxMonSlabs = (2 * RxMonitorBuffers + RxSlabBuffers - 1) / RxSlabBuffers,
    RxRefillEntries = 4096, RxRbm = 6, RxReapBudget = 32,
    QccRxPaddingWord = 44, QccRxLength = 76, QccRxDecap = 80, QccRxRssi = 92,
    QccRxFrequency = 104, QccRxError = 124,
    QccRxDone = 128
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
    USHORT RxCookies[RxBuffers], RxPending[RxBuffers];
    PEACH_HTT_RX_STATS RxStats;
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
ReapRxBuffer(PEACH_DP *dp, ULONG Cookie, ULONG Address, BOOLEAN CheckToken, ULONG Token, ULONG Hi,
             BOOLEAN Deliver, PEACH_DP_MGMT Mgmt, PVOID Context)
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
    taken = (dp->RxPendingRead + dp->RxPendingUsed) % RxBuffers;
    dp->RxPending[taken] = (USHORT)Cookie;
    ++dp->RxPendingUsed;
    rx = (const ULONG *)((const UCHAR *)dp->RxData[index / RxSlabBuffers].Va +
                         (index % RxSlabBuffers) * RxBufferBytes);
    if (Deliver && (rx[QccRxDone / 4] & 0x80000000UL) &&
        !(rx[QccRxError / 4] & 0x80000000UL)) {
        ULONG length = rx[QccRxLength / 4] & 0x3fff;
        ULONG phy = rx[QccRxFrequency / 4], channel = phy & 0xff, freq = 0;
        ULONG decap = (rx[QccRxDecap / 4] >> 8) & 3;
        ULONG payload = PeachRxPayloadOffset + ((rx[QccRxPaddingWord / 4] >> 26) & 3);
        ULONG snr = rx[QccRxRssi / 4] & 0xff;
        const UCHAR *frame = (const UCHAR *)rx + payload;

        if ((phy >> 16) >= 5925 && (phy >> 16) <= 7125)
            freq = phy >> 16; // The scan's channel list excludes 6 GHz.
        else if (channel >= 1 && channel <= 14)
            freq = channel == 14 ? 2484 : 2407 + 5 * channel;
        else if (channel >= 36 && channel <= 173)
            freq = 5000 + 5 * channel;
        if (decap == 0 && length >= 4)
            length -= 4; // Raw MSDU length includes the trailing FCS.
        if (decap <= 1 && length >= 36 && length <= RxBufferBytes - payload - (decap == 0 ? 4 : 0) &&
            snr < 95 && freq &&
            (frame[0] == 0x80 || frame[0] == 0x50)) {
            ++dp->RxStats.DpMgmt;
            Mgmt(Context, frame, length, freq, (LONG)snr - 95);
        }
    }
    RtlZeroMemory((PVOID)rx, RxBufferBytes);
}

static NTSTATUS
PollHostRing(PEACH_DP *dp, ULONG RingIndex, PEACH_DP_MGMT Mgmt, PVOID Context)
{
    const PEACH_DP_RING_SPEC *ring = &DpRingSpecs[RingIndex];
    volatile ULONG *readPtr = dp->Rdp.Va;
    const ULONG *descriptors = dp->Rings[RingIndex].Va;
    ULONG words = readPtr[ring->RingId], head, n = 0;
    ULONG cursor = dp->DpConsumer[RingIndex];

    KeMemoryBarrier();
    if (words >= ring->Entries * ring->EntryWords || words % ring->EntryWords) {
        dp->RxStats.LastPointer = words;
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    head = words / ring->EntryWords;
    while (cursor != head && n < RxReapBudget) {
        const ULONG *desc = descriptors + cursor * ring->EntryWords;
        if (RingIndex == DpRingRxRel) {
            ULONG info = desc[2], source = info & 7;

            ++dp->RxStats.WbmCompleted;
            if ((source == 1 || source == 2) && !(info & 0x800001c0UL)) {
                if (info & 0x10000)
                    ReapRxBuffer(dp, (desc[7] >> 8) & 0xfffff, desc[6], TRUE, desc[0], desc[1], FALSE, Mgmt, Context);
                else if (!(desc[1] & 0xff))
                    ReapRxBuffer(dp, desc[1] >> 12, desc[0], FALSE, 0, 0, FALSE, Mgmt, Context);
            }
        } else {
            ++dp->RxStats.ReoCompleted;
            if (!(desc[7] & 1) && !(desc[1] & 0xff))
                ReapRxBuffer(dp, desc[1] >> 12, desc[0], FALSE, 0, 0,
                             RingIndex != DpRingReoExcept && !(desc[4] & 4), Mgmt, Context);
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

NTSTATUS
PeachDpRxPoll(PEACH_DP *dp, PEACH_DP_MGMT Mgmt, PVOID Context)
{
    volatile ULONG *readPtr, *writePtr;
    ULONG i, delta, tail = 0, startHead;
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
            return STATUS_DEVICE_PROTOCOL_ERROR;
        }
        slot = words / ring->EntryWords;
        delta = (slot + ring->Entries - dp->RxCursor[i]) % ring->Entries;
        dp->RxCursor[i] = slot;
        if (i == RxRefill) {
            tail = slot;
            dp->RxStats.RefillTaken += delta;
        } else if (i == RxError && delta) {
            // These completions can reference WBM link descriptors. Drain the
            // ring without treating a link as a host packet or reusing its DMA.
            dp->RxStats.RxdmaErrors += delta;
            writePtr[ring->HostId - RxLmacBase] = words;
        } else if (i >= RxMonitor0) {
            dp->RxStats.MonitorTaken += delta;
        } else if (i == RxMac0 || i == RxMac1) {
            dp->RxStats.MacTaken[i - RxMac0] += delta;
        }
    }
    status = EnterWindowed(dp);
    if (!NT_SUCCESS(status))
        return status;
    status = PollHostRing(dp, DpRingRxRel, Mgmt, Context);
    if (NT_SUCCESS(status))
        status = PollHostRing(dp, DpRingReoExcept, Mgmt, Context);
    for (i = DpRingReoDst0; NT_SUCCESS(status) && i <= DpRingReoDst7; ++i)
        status = PollHostRing(dp, i, Mgmt, Context);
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
    return STATUS_SUCCESS;
}

VOID
PeachDpRxStats(const PEACH_DP *dp, PEACH_HTT_RX_STATS *Stats)
{
    if (dp)
        *Stats = dp->RxStats;
    else
        RtlZeroMemory(Stats, sizeof(*Stats));
}

VOID
PeachDpCleanup(PEACH_DP *dp)
{
    ULONG i;

    if (!dp)
        return;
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
