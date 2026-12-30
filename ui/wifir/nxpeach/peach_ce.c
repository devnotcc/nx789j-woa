#include <ntifs.h>
#include "nxpeach.h"
#include "peach_scan.h"

// QCC2072 CE SRNG layout and WCN7850 pipe sizes, checked against the Peach
// patch 0078, Linux ath12k wifi7 HAL and the stock Peach MMIO trace.
enum {
    WindowSelect = 0x3278, WindowStart = 0x80000, CeWindow = 0x37,
    WindowEnable = 0x40000000, ShadowBase = 0x8fc, CeBase = 0x01b80000,
    CeStride = 0x2000, CeDestination = 0x1000, CeStatus = 0x58, CeMaxLength = 0xb0,
    RingBaseHigh = 4, RingId = 8, RingMisc = 0x10,
    RingHeadAddr = 0x14, RingTailAddr = 0x1c,
    RingProducerInt = 0x24, RingConsumerInt = 0x30, RingLowThresh = 0x34,
    RingMsiHigh = 0x4c, RingEnable = 0x40, RingNoLoop = 2,
    CeHead = 0x400, CeStatusHead = 0x408, CeTail = 4,
    CeStatusId = 100, Ce1Buffer = 2048, Ce2Buffer = 4096, CeSlabEntries = 32,
    WbmIdleLinkHpAbs = 0x00a34000UL + 0x000030b8UL,

    HtcHeader = 8, HtcReady = 1, HtcConnect = 2, HtcConnectResponse = 3, HtcSetupEx = 5,
    HtcNoCredit = 8, HtcNeedCreditUpdate = 1, HtcMaxEndpoints = 9, HtcTrailer = 2,
    HtcBundle = 0xf0, HtcRecordCredits = 1,
    HtcHtt = 0x300, HtcWmi = 0x100,
    HttVersion = 0, HttSrngSetup = 0x0b, HttRxFilter = 0x0c, HttPpduCfg = 0x11,
    HttPpduInd = 0x1d, HttVersionMajor = 3, HttControlCeLimit = 256,

    WmiInitCmdId = 1, WmiServiceReady = 1, WmiReady = 2, WmiServiceAvailable = 3,
    WmiServiceReadyExt = 0x4009, WmiServiceReadyExt2 = 0x4022,
    WmiRegChannels = 0x3a001, WmiCountry = 0x3a002, WmiRegChannelsExt = 0x3a003,
    WmiArrayU32 = 0x10, WmiArrayStruct = 0x12, WmiArrayFixed = 0x13,
    WmiTagServiceReady = 0x20, WmiTagRegCaps = 0x21, WmiTagHostMemReq = 0x22, WmiTagReady = 0x23,
    WmiTagInitCmd = 0x4a, WmiTagResourceConfig = 0x4b, WmiTagHostMemChunk = 0x4c,
    WmiTagMacPhy = 0x210, WmiTagHwMode = 0x211, WmiTagNumModes = 0x212,
    WmiTagPhyReg = 0x213, WmiTagNumPhys = 0x214, WmiTagServiceAvailable = 0x22f,
    WmiTagRegChannels = 0x261, WmiTagCountry = 0x264, WmiTagReadyExt2 = 0x334,
    WmiTagRegChannelsExt = 0x3aa,

    WmiServiceExt2 = 220, WmiServiceRegCcExt = 281, WmiServicePeerMetadataV1ab = 365,
    WmiFrameLimit = 12, WmiMemReqMax = 32, WmiHostChunkMax = 64, WmiHostChunkBytesMax = 524288,
    WmiHwModeMax = 8, WmiMacPhyMax = 8, WmiRegCapMax = 4, CePollMs = 1
};

typedef enum {
    Ce0Source, Ce1Destination, Ce1Status, Ce2Destination, Ce2Status, Ce3Source, Ce4Source,
    CeRingCount
} PEACH_CE_RING_INDEX;

typedef struct {
    ULONG Pipe, Entries, EntryWords, BaseOffset, HeadOffset, BufferBytes;
    BOOLEAN DeviceProduces;
} PEACH_CE_RING_LAYOUT;

static const PEACH_CE_RING_LAYOUT CeLayout[CeRingCount] = {
    {0,   16, 4, 0,                           CeHead,       0,         FALSE},
    {1,  512, 2, CeDestination,               CeHead,       Ce1Buffer, FALSE},
    {1,  512, 4, CeDestination + CeStatus,    CeStatusHead, Ce1Buffer, TRUE},
    {2,   64, 2, CeDestination,               CeHead,       Ce2Buffer, FALSE},
    {2,   64, 4, CeDestination + CeStatus,    CeStatusHead, Ce2Buffer, TRUE},
    {3,   32, 4, 0,                           CeHead,       0,         FALSE},
    {4, 2048, 4, 0,                           CeHead,       0,         FALSE}
};

C_ASSERT(CeRingCount + 1 == PEACH_CE_SHADOW_COUNT);

typedef struct {
    PEACH_DMA Descriptors;
    ULONG HostIndex;
} PEACH_CE_RING;

typedef struct {
    ULONG Id, Bytes;
    UCHAR Data[Ce2Buffer];
} PEACH_WMI_FRAME;

typedef struct {
    ULONG ReqId, UnitSize, NumUnitInfo, NumUnits;
} PEACH_WMI_MEM_REQ;

typedef struct {
    ULONG ReqId, Address, Bytes, Ignored;
} PEACH_WMI_MEM_CHUNK;

typedef struct {
    ULONG HwModeId, PhyIdMap, ConfigType;
} PEACH_WMI_HW_MODE;

typedef struct {
    ULONG HwModeId, PdevId, PhyId, SupportedFlags, SupportedBands, AmpduDensity;
    ULONG Tx2G, Rx2G, Tx5G, Rx5G;
} PEACH_WMI_MAC_PHY;

typedef struct {
    ULONG PhyId, EepromRd, EepromRdExt, RegCap1, RegCap2, WirelessModes;
    ULONG Low2Ghz, High2Ghz, Low5Ghz, High5Ghz;
} PEACH_WMI_REG_CAP;

typedef struct {
    ULONG TlvHeader;
    ULONG AbiVersion0, AbiVersion1, AbiNs0, AbiNs1, AbiNs2, AbiNs3;
    ULONG NumHostMemChunks;
} PEACH_WMI_INIT_CMD;

typedef struct {
    ULONG TlvHeader;
    ULONG NumVdevs, NumPeers, NumOffloadPeers, NumOffloadReorderBuffs, NumPeerKeys, NumTids;
    ULONG AstSkidLimit, TxChainMask, RxChainMask, RxTimeoutPri[4], RxDecapMode;
    ULONG ScanMaxPendingReq, BmissOffloadMaxVdev, RoamOffloadMaxVdev, RoamOffloadMaxApProfiles;
    ULONG NumMcastGroups, NumMcastTableElems, Mcast2UcastMode, TxDbgLogSize, NumWdsEntries;
    ULONG DmaBurstSize, MacAggrDelim, RxSkipDefragTimeoutDupCheck, VowConfig, GtkOffloadMaxVdev;
    ULONG NumMsduDesc, MaxFragEntries, NumTdlsVdevs, NumTdlsConnTableEntries, BeaconTxOffloadMaxVdev;
    ULONG NumMulticastFilterEntries, NumWowFilters, NumKeepAlivePattern, KeepAlivePatternSize;
    ULONG MaxTdlsConcurrentSleepSta, MaxTdlsConcurrentBufferSta, WmiSendSeparate;
    ULONG NumOcbVdevs, NumOcbChannels, NumOcbSchedules, Flag1, SmartAntCap;
    ULONG BkMinFree, BeMinFree, ViMinFree, VoMinFree, AllocFragDescForDataPkt;
    ULONG NumNsExtTuplesCfg, BpfInstructionSize, MaxBssidRxFilters, UsePdevId;
    ULONG MaxNumDbsScanDutyCycle, MaxNumGroupKeys, PeerMapUnmapVersion, SchedParams;
    ULONG TwtApPdevCount, TwtApStaCount, MaxNloSsids, NumPktFilters, NumMaxStaVdevs;
    ULONG MaxBssidIndicator, UlRespConfig, MsduFlowOverrideConfig0, MsduFlowOverrideConfig1;
    ULONG Flags2, HostServiceFlags, MaxRnrNeighbours, EmaMaxVapCnt, EmaMaxProfilePeriod;
} PEACH_WMI_RESOURCE_CONFIG;

typedef struct {
    ULONG TlvHeader;
    ULONG ReqId, Ptr, Size;
} PEACH_WMI_HOST_MEM_CHUNK_TLV;

C_ASSERT(sizeof(PEACH_WMI_INIT_CMD) == 32);
C_ASSERT(sizeof(PEACH_WMI_RESOURCE_CONFIG) == 292);
C_ASSERT(sizeof(PEACH_WMI_HOST_MEM_CHUNK_TLV) == 16);

typedef struct {
    PEACH_DEVICE *Device;
    WDFKEY Key;
    PEACH_DP *Dp;
    PEACH_SCAN *Scan;
    PEACH_DMA Pointers, ControlTx, WmiTx, HttTx;
    PEACH_DMA Rx1[512 / CeSlabEntries], Rx2[64 / CeSlabEntries];
    PEACH_DMA HostMemDma[WmiHostChunkMax];
    PEACH_CE_RING Ring[CeRingCount];
    BOOLEAN WindowSelected, Published, HostMemPublished;
    BOOLEAN HtcBooted, BaseReady, ExtReady, Ext2Ready, FinalReady, MacValid;
    BOOLEAN ServiceBitmapDone, Ext2BitmapDone;
    ULONG SavedWindow, WindowReadback, FramesSeen, FramesSaved, LastHtc, LastWmi, Rx1Count, Rx2Count;
    ULONG ExpectedService, WmiEndpoint, HttEndpoint, WmiMaxMessage, HttMaxMessage;
    ULONG HttTxCount, HttRxCount, HttLastTx, HttLastRx, HttVersionWord;
    ULONG HttSetupCount, HttFilterCount, HttPpduCount, HttPpduCfgCount, HttMirror;
    BOOLEAN HttVersionSeen;
    PEACH_HTT_RX_RING HttRings[PEACH_HTT_RX_RINGS];
    ULONG HtcCredits, HtcCreditSize, MaxEndpoints, LastConnectStatus, LastRing, LastPointer;
    ULONG WmiTxCredits, WmiSeqNo, WmiTxCount, LastWmiCmd, WmiCreditReports;
    ULONG DpLastReg, DpLastRingId, CmemBaseUsed;
    ULONG InitStatus, RfChains, PhyCaps, NumPhys, NumModes, NumMemReqs, MaxTxMsdu, MaxFrag;
    ULONG MaxScanChannels;
    ULONG NumMacs, MaxSupportedMacs, TxRxChains, RegDbVersion;
    ULONG MaxMsduqPerTid, DefaultMsduqPerTid;
    ULONG MemReqParsedCount, HostChunkCount, HostMemBytes;
    ULONG HwModeCount, MacPhyCount, RegCapCount;
    ULONG ServiceBitmap[16];
    UCHAR Mac[6], ExtraMacs[8][6];
    PEACH_WMI_MEM_REQ MemReqs[WmiMemReqMax];
    PEACH_WMI_MEM_CHUNK HostChunks[WmiHostChunkMax];
    PEACH_WMI_HW_MODE HwModes[WmiHwModeMax];
    PEACH_WMI_MAC_PHY MacPhyCaps[WmiMacPhyMax];
    PEACH_WMI_REG_CAP RegCaps[WmiRegCapMax];
    PEACH_WMI_FRAME Frames[WmiFrameLimit];
    ULONG TxLog[48][5], TxLogCount; // owner 0.20.0.2/3
    // owner 0.20.0.9 LinkTxHist: [0] timeout [1] busy [2] not ready [3] other status [4+r] TQM reason r
    // [20+r] FW status r [36] other source [37] ok [38] last fail info0 [39] its w3 [40] sum latency (100 us)
    // [41] max latency [42] frames [43] ucast fails
    ULONG TxHist[48];
} PEACH_CE;

ULONG
PeachCeShadowConfig(ULONG *Addresses)
{
    ULONG i;

    for (i = 0; i < CeRingCount; ++i) {
        const PEACH_CE_RING_LAYOUT *layout = &CeLayout[i];

        Addresses[i] = CeBase + layout->Pipe * CeStride + layout->HeadOffset;
        if (layout->BaseOffset)
            Addresses[i] += CeDestination;
        if (layout->DeviceProduces)
            Addresses[i] += CeTail;
    }
    Addresses[CeRingCount] = WbmIdleLinkHpAbs;
    return CeRingCount + 1;
}

static ULONG
Le32(const UCHAR *Data)
{
    ULONG value;

    RtlCopyMemory(&value, Data, sizeof(value));
    return value;
}

static ULONG
WmiTlvHdr(ULONG Tag, ULONG Len)
{
    return ((Tag & 0xffffUL) << 16) | (Len & 0xffffUL);
}

static BOOLEAN
ServiceBit(const PEACH_CE *c, ULONG ServiceId)
{
    ULONG idx = ServiceId / 32;

    if (idx >= RTL_NUMBER_OF(c->ServiceBitmap))
        return FALSE;
    return (c->ServiceBitmap[idx] & (1UL << (ServiceId % 32))) != 0;
}

static VOID
Save(PEACH_CE *c, PCWSTR Name, ULONG Type, const VOID *Data, ULONG Bytes)
{
    UNICODE_STRING name;

    if (!c->Key)
        return;
    RtlInitUnicodeString(&name, Name);
    (void)WdfRegistryAssignValue(c->Key, &name, Type, Bytes, (PVOID)Data);
}

static VOID
SaveUlong(PEACH_CE *c, PCWSTR Name, ULONG Value)
{
    Save(c, Name, REG_DWORD, &Value, sizeof(Value));
}

static ULONGLONG
CeClock(VOID)
{
    ULONG64 qpc;

    return KeQueryInterruptTimePrecise(&qpc);
}

static ULONG
ReadReg(PEACH_CE *c, ULONG Offset)
{
    return READ_REGISTER_ULONG((PULONG)(c->Device->Bar + Offset));
}

static VOID
WriteReg(PEACH_CE *c, ULONG Offset, ULONG Value)
{
    WRITE_REGISTER_ULONG((PULONG)(c->Device->Bar + Offset), Value);
}

static ULONG
RingReg(const PEACH_CE_RING_LAYOUT *layout)
{
    return WindowStart + layout->Pipe * CeStride + layout->BaseOffset;
}

static ULONG
RingHeadReg(const PEACH_CE_RING_LAYOUT *layout)
{
    ULONG ce = WindowStart + layout->Pipe * CeStride;

    return ce + (layout->BaseOffset ? CeDestination : 0) + layout->HeadOffset;
}

static VOID
WaitTick(PEACH_CE *c)
{
    LARGE_INTEGER delay;

    delay.QuadPart = -CePollMs * 10000;
    (void)KeWaitForSingleObject(&c->Device->Bhi.Event, Executive, KernelMode, FALSE, &delay);
}

static NTSTATUS
WaitForM0(PEACH_CE *c)
{
    ULONGLONG deadline = CeClock() + 10000000ULL;

    for (;;) {
        NTSTATUS status = PeachMhiControlPoll(c->Device);

        if (status != STATUS_DEVICE_NOT_READY)
            return status;
        if (CeClock() >= deadline)
            return STATUS_IO_TIMEOUT;
        WaitTick(c);
    }
}

static NTSTATUS
AllocSlabs(PEACH_CE *c, PEACH_DMA *Slabs, ULONG Count, ULONG BufferBytes)
{
    ULONG i;

    for (i = 0; i < Count; ++i) {
        NTSTATUS status;

        if (PeachMhiStopped(c->Device))
            return STATUS_CANCELLED;
        status = PeachAllocateDma(c->Device, &Slabs[i], CeSlabEntries * BufferBytes);
        if (!NT_SUCCESS(status))
            return status;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
AllocateRings(PEACH_CE *c)
{
    ULONG i;
    NTSTATUS status = PeachAllocateDma(c->Device, &c->Pointers, PAGE_SIZE);

    if (NT_SUCCESS(status))
        status = PeachAllocateDma(c->Device, &c->ControlTx, PAGE_SIZE);
    if (NT_SUCCESS(status))
        status = PeachAllocateDma(c->Device, &c->WmiTx, PAGE_SIZE);
    for (i = 0; NT_SUCCESS(status) && i < CeRingCount; ++i) {
        const PEACH_CE_RING_LAYOUT *layout = &CeLayout[i];
        ULONG bytes = layout->Entries * layout->EntryWords * sizeof(ULONG);

        status = PeachAllocateDma(c->Device, &c->Ring[i].Descriptors, bytes);
    }
    if (NT_SUCCESS(status))
        status = AllocSlabs(c, c->Rx1, RTL_NUMBER_OF(c->Rx1), Ce1Buffer);
    if (NT_SUCCESS(status))
        status = AllocSlabs(c, c->Rx2, RTL_NUMBER_OF(c->Rx2), Ce2Buffer);
    if (NT_SUCCESS(status))
        status = PeachDpAllocate(c->Device, &c->Dp);
    return status;
}

static NTSTATUS
SelectCe(PEACH_CE *c)
{
    ULONG selected;
    ULONG i;

    if (PeachMhiStopped(c->Device))
        return STATUS_CANCELLED;
    c->SavedWindow = ReadReg(c, WindowSelect);
    if (c->SavedWindow == MAXULONG)
        return STATUS_DEVICE_NOT_CONNECTED;
    selected = (c->SavedWindow & ~0x3fUL) | WindowEnable | CeWindow;
    WriteReg(c, WindowSelect, selected);
    c->WindowSelected = TRUE;
    c->WindowReadback = ReadReg(c, WindowSelect);
    if (c->WindowReadback != selected)
        return STATUS_DEVICE_CONFIGURATION_ERROR;

    // Refuse to reprogram a live ring, including on an unexpected warm start.
    for (i = 0; i < CeRingCount; ++i) {
        ULONG misc = ReadReg(c, RingReg(&CeLayout[i]) + RingMisc);

        c->LastRing = i;
        if (misc == MAXULONG)
            return STATUS_DEVICE_NOT_CONNECTED;
        if (misc & RingEnable)
            return STATUS_DEVICE_BUSY;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
ProgramRing(PEACH_CE *c, ULONG Index)
{
    const PEACH_CE_RING_LAYOUT *layout = &CeLayout[Index];
    ULONG reg = RingReg(layout), head = RingHeadReg(layout);
    ULONG address = c->Ring[Index].Descriptors.Logical.LowPart;
    ULONG addressHi = (ULONG)c->Ring[Index].Descriptors.Logical.HighPart & 0xffUL;
    ULONG pointer = c->Pointers.Logical.LowPart + Index * sizeof(ULONG);
    ULONG pointerHi = (ULONG)c->Pointers.Logical.HighPart;
    ULONG misc = RingEnable;

    c->LastRing = Index;
    if (PeachMhiStopped(c->Device))
        return STATUS_CANCELLED;
    c->Published = TRUE;
    c->Device->Bhi.Retained = TRUE;
    KeMemoryBarrier();
    WriteReg(c, reg + RingMsiHigh, 0); // Keep CE interrupt delivery disabled.
    WriteReg(c, reg, address);
    WriteReg(c, reg + RingBaseHigh, addressHi | ((layout->Entries * layout->EntryWords) << 8));
    if (layout->DeviceProduces) {
        WriteReg(c, reg + RingId, ((CeStatusId + layout->Pipe) << 8) | layout->EntryWords);
        WriteReg(c, reg + RingProducerInt, 0);
        WriteReg(c, reg + RingHeadAddr, pointer);
        WriteReg(c, reg + RingHeadAddr + 4, pointerHi);
    } else {
        WriteReg(c, reg + RingId, layout->EntryWords);
        WriteReg(c, reg + RingConsumerInt, 0);
        WriteReg(c, reg + RingLowThresh, 0);
        WriteReg(c, reg + RingTailAddr, pointer);
        WriteReg(c, reg + RingTailAddr + 4, pointerHi);
        misc |= RingNoLoop;
    }
    WriteReg(c, head, 0);
    WriteReg(c, head + CeTail, 0);
    if (ReadReg(c, reg) != address)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    WriteReg(c, reg + RingMisc, misc);
    return (ReadReg(c, reg + RingMisc) & (RingEnable | RingNoLoop)) == misc ?
           STATUS_SUCCESS : STATUS_DEVICE_PROTOCOL_ERROR;
}

static VOID
RingDoorbell(PEACH_CE *c, ULONG Index)
{
    KeMemoryBarrier();
    WriteReg(c, ShadowBase + Index * sizeof(ULONG), c->Ring[Index].HostIndex * CeLayout[Index].EntryWords);
}

static UCHAR *
RxBuffer(PEACH_DMA *Slabs, ULONG BufferBytes, ULONG Slot, ULONG *AddressLo, ULONG *AddressHi)
{
    PEACH_DMA *slab = &Slabs[Slot / CeSlabEntries];
    ULONG offset = (Slot % CeSlabEntries) * BufferBytes;
    ULONGLONG addr = (ULONGLONG)slab->Logical.QuadPart + offset;

    *AddressLo = (ULONG)(addr & 0xffffffffULL);
    *AddressHi = (ULONG)((addr >> 32) & 0xffULL);
    return (UCHAR *)slab->Va + offset;
}

static VOID
PostRx(PEACH_CE *c, ULONG Index, PEACH_DMA *Slabs)
{
    PEACH_CE_RING *ring = &c->Ring[Index];
    ULONG *desc = ring->Descriptors.Va;
    ULONG slot = ring->HostIndex;
    ULONG lo = 0, hi = 0;

    (void)RxBuffer(Slabs, CeLayout[Index].BufferBytes, slot, &lo, &hi);
    desc[slot * 2] = lo;
    desc[slot * 2 + 1] = hi;
    ring->HostIndex = (slot + 1) % CeLayout[Index].Entries;
}

static NTSTATUS
DeviceIndex(PEACH_CE *c, ULONG Index, ULONG *Slot)
{
    volatile ULONG *pointers = c->Pointers.Va;
    const PEACH_CE_RING_LAYOUT *layout = &CeLayout[Index];
    ULONG position = pointers[Index];

    KeMemoryBarrier();
    c->LastRing = Index;
    c->LastPointer = position;
    if (position >= layout->Entries * layout->EntryWords || position % layout->EntryWords)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    *Slot = position / layout->EntryWords;
    return STATUS_SUCCESS;
}

static NTSTATUS
ProgramCe(PEACH_CE *c)
{
    ULONG i;
    NTSTATUS status = SelectCe(c);

    if (!NT_SUCCESS(status))
        return status;
    for (i = 0; i < CeRingCount; ++i) {
        status = ProgramRing(c, i);
        if (!NT_SUCCESS(status))
            return status;
    }
    for (i = Ce1Destination; i <= Ce2Destination; i += Ce2Destination - Ce1Destination) {
        ULONG j, reg = RingReg(&CeLayout[i]) + CeMaxLength;
        ULONG maxLength = ReadReg(c, reg);
        ULONG bufBytes = CeLayout[i].BufferBytes;
        PEACH_DMA *slabs = i == Ce1Destination ? c->Rx1 : c->Rx2;

        if (maxLength == MAXULONG)
            return STATUS_DEVICE_NOT_CONNECTED;
        WriteReg(c, reg, (maxLength & ~0xffffUL) | bufBytes);
        if ((ReadReg(c, reg) & 0xffff) != bufBytes)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        for (j = 0; j < CeLayout[i].Entries - 2; ++j)
            PostRx(c, i, slabs);
        if (PeachMhiStopped(c->Device))
            return STATUS_CANCELLED;
        RingDoorbell(c, i);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
ParseWmiTlv(PEACH_CE *c, ULONG Id, ULONG Tag, const UCHAR *Data, ULONG Bytes)
{
    ULONG i;

    switch (Tag) {
    case WmiTagServiceReady:
        if (Id != WmiServiceReady || Bytes < 32 * sizeof(ULONG))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        c->PhyCaps = Le32(Data + 7 * 4);
        c->MaxFrag = Le32(Data + 8 * 4);
        c->RfChains = Le32(Data + 9 * 4);
        c->NumMemReqs = Le32(Data + 18 * 4);
        c->MaxScanChannels = Le32(Data + 19 * 4);
        c->MaxSupportedMacs = Le32(Data + 26 * 4);
        c->TxRxChains = Le32(Data + 29 * 4);
        c->MaxTxMsdu = Le32(Data + 31 * 4);
        c->BaseReady = TRUE;
        break;
    case WmiArrayU32:
        if (Id == WmiServiceReady && !c->ServiceBitmapDone) {
            if (Bytes < 32 * sizeof(ULONG))
                return STATUS_DEVICE_PROTOCOL_ERROR;
            for (i = 0; i < 32; ++i)
                c->ServiceBitmap[i / 8] |= (Le32(Data + i * 4) & 0xfUL) << ((i % 8) * 4);
            c->ServiceBitmapDone = TRUE;
        } else if (Id == WmiServiceAvailable && !c->Ext2BitmapDone) {
            ULONG words = Bytes / sizeof(ULONG);

            if (words < 4)
                return STATUS_DEVICE_PROTOCOL_ERROR;
            for (i = 0; i < min(words, 8UL); ++i)
                c->ServiceBitmap[8 + i] = Le32(Data + i * 4);
            c->Ext2BitmapDone = TRUE;
        }
        break;
    case WmiTagServiceAvailable:
        if (Id == WmiServiceAvailable && Bytes >= 20) {
            ULONG base = Le32(Data);

            if (base >= 128 && base % 32 == 0 && base / 32 <= RTL_NUMBER_OF(c->ServiceBitmap) - 4)
                for (i = 0; i < 4; ++i)
                    c->ServiceBitmap[base / 32 + i] = Le32(Data + 4 + i * 4);
        }
        break;
    case WmiTagHostMemReq:
        if (Id == WmiServiceReady && Bytes >= 16 && c->MemReqParsedCount < WmiMemReqMax) {
            PEACH_WMI_MEM_REQ *req = &c->MemReqs[c->MemReqParsedCount++];

            req->ReqId = Le32(Data + 0);
            req->UnitSize = Le32(Data + 4);
            req->NumUnitInfo = Le32(Data + 8);
            req->NumUnits = Le32(Data + 12);
        }
        break;
    case WmiTagNumModes:
        if (Bytes < 8)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        c->NumModes = Le32(Data);
        break;
    case WmiTagNumPhys:
        if (Bytes < 4)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        c->NumPhys = Le32(Data);
        break;
    case WmiTagHwMode:
        if (Bytes >= 12 && c->HwModeCount < WmiHwModeMax) {
            PEACH_WMI_HW_MODE *mode = &c->HwModes[c->HwModeCount++];

            mode->HwModeId = Le32(Data + 0);
            mode->PhyIdMap = Le32(Data + 4);
            mode->ConfigType = Le32(Data + 8);
        }
        break;
    case WmiTagMacPhy:
        if (Bytes >= 24 && c->MacPhyCount < WmiMacPhyMax) {
            PEACH_WMI_MAC_PHY *cap = &c->MacPhyCaps[c->MacPhyCount++];

            cap->HwModeId = Le32(Data + 0);
            cap->PdevId = Le32(Data + 4);
            cap->PhyId = Le32(Data + 8);
            cap->SupportedFlags = Le32(Data + 12);
            cap->SupportedBands = Le32(Data + 16);
            cap->AmpduDensity = Le32(Data + 20);
            if (Bytes >= 88) {
                cap->Tx2G = Le32(Data + 48);
                cap->Rx2G = Le32(Data + 52);
                cap->Tx5G = Le32(Data + 80);
                cap->Rx5G = Le32(Data + 84);
            }
        }
        break;
    case WmiTagPhyReg:
        if (Bytes >= 40 && c->RegCapCount < WmiRegCapMax) {
            PEACH_WMI_REG_CAP *reg = &c->RegCaps[c->RegCapCount++];

            reg->PhyId = Le32(Data + 0);
            reg->EepromRd = Le32(Data + 4);
            reg->EepromRdExt = Le32(Data + 8);
            reg->RegCap1 = Le32(Data + 12);
            reg->RegCap2 = Le32(Data + 16);
            reg->WirelessModes = Le32(Data + 20);
            reg->Low2Ghz = Le32(Data + 24);
            reg->High2Ghz = Le32(Data + 28);
            reg->Low5Ghz = Le32(Data + 32);
            reg->High5Ghz = Le32(Data + 36);
        }
        break;
    case WmiTagReadyExt2:
        if (Bytes < 4)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        c->RegDbVersion = Le32(Data);
        if (Bytes >= 13 * sizeof(ULONG)) {
            c->MaxMsduqPerTid = Le32(Data + 11 * sizeof(ULONG));
            c->DefaultMsduqPerTid = Le32(Data + 12 * sizeof(ULONG));
        }
        break;
    case WmiTagReady:
        if (Id != WmiReady || Bytes < 52)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        RtlCopyMemory(c->Mac, Data + 24, sizeof(c->Mac));
        c->MacValid = (c->Mac[0] | c->Mac[1] | c->Mac[2] | c->Mac[3] | c->Mac[4] | c->Mac[5]) != 0 &&
                      !(c->Mac[0] & 1);
        c->InitStatus = Le32(Data + 32);
        c->NumMacs = Le32(Data + 40);
        c->FinalReady = TRUE;
        break;
    case WmiArrayFixed:
        if (Id == WmiReady && c->NumMacs) {
            ULONG entries = Bytes / 8;

            for (i = 0; i < min(c->NumMacs, min(entries, RTL_NUMBER_OF(c->ExtraMacs))); ++i)
                RtlCopyMemory(c->ExtraMacs[i], Data + 8 * i, sizeof(c->ExtraMacs[i]));
        }
        break;
    case WmiTagRegCaps:
    case WmiTagRegChannels:
    case WmiTagRegChannelsExt:
    case WmiTagCountry:
        break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
ParseWmiTlvs(PEACH_CE *c, ULONG Id, const UCHAR *Data, ULONG Bytes, ULONG Depth)
{
    while (Bytes) {
        ULONG header, tag, len;
        NTSTATUS status;

        if (Bytes < sizeof(ULONG))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        header = Le32(Data);
        tag = header >> 16;
        len = header & 0xffff;
        Data += 4;
        Bytes -= 4;
        if (len > Bytes)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        if (tag == WmiArrayStruct && Depth < 4)
            status = ParseWmiTlvs(c, Id, Data, len, Depth + 1);
        else
            status = ParseWmiTlv(c, Id, tag, Data, len);
        if (!NT_SUCCESS(status))
            return status;
        Data += len;
        Bytes -= len;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
WmiPacket(PEACH_CE *c, const UCHAR *Data, ULONG Bytes)
{
    ULONG id;
    NTSTATUS status;

    if (Bytes < sizeof(ULONG) || Bytes > Ce2Buffer - HtcHeader)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    id = Le32(Data) & 0xffffff;
    c->LastWmi = id;
    ++c->FramesSeen;
    if (c->Scan)
        PeachScanEvent(c->Scan, id, Data + sizeof(ULONG), Bytes - sizeof(ULONG));
    switch (id) {
    case WmiServiceReady:
    case WmiReady:
    case WmiServiceAvailable:
    case WmiServiceReadyExt:
    case WmiServiceReadyExt2:
    case WmiRegChannels:
    case WmiRegChannelsExt:
    case WmiCountry:
        if (c->Device->Mode < PeachConnect && c->FramesSaved < WmiFrameLimit) {
            PEACH_WMI_FRAME *frame = &c->Frames[c->FramesSaved++];

            frame->Id = id;
            frame->Bytes = Bytes - 4;
            RtlCopyMemory(frame->Data, Data + 4, frame->Bytes);
        }
        status = ParseWmiTlvs(c, id, Data + 4, Bytes - 4, 0);
        if (!NT_SUCCESS(status))
            return status;
        if (id == WmiServiceReadyExt)
            c->ExtReady = TRUE;
        else if (id == WmiServiceReadyExt2)
            c->Ext2Ready = TRUE;
        else if (id == WmiReady && (!c->FinalReady || c->InitStatus))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
ProcessHtcTrailer(PEACH_CE *c, const UCHAR *Trailer, ULONG Bytes)
{
    while (Bytes) {
        ULONG recId, recLen, count, i;

        if (Bytes < 4)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        recId = Trailer[0];
        recLen = Trailer[1];
        if (recLen > Bytes - 4)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        if (recId == HtcRecordCredits) {
            if (recLen < 4 || (recLen % 4))
                return STATUS_DEVICE_PROTOCOL_ERROR;
            count = recLen / 4;
            for (i = 0; i < count; ++i) {
                UCHAR eid = Trailer[4 + i * 4];
                UCHAR credits = Trailer[4 + i * 4 + 1];

                if (eid < HtcMaxEndpoints && c->WmiEndpoint && eid == c->WmiEndpoint) {
                    c->WmiTxCredits += credits;
                    ++c->WmiCreditReports;
                }
            }
        }
        Trailer += 4 + recLen;
        Bytes -= 4 + recLen;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
HtcPacket(PEACH_CE *c, const UCHAR *Data, ULONG Bytes)
{
    ULONG header, endpoint, flags, length, trailer, message, value, responseEndpoint, responseMax;
    NTSTATUS status;

    if (Bytes < HtcHeader)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    header = Le32(Data);
    endpoint = header & 0xff;
    flags = (header >> 8) & 0xff;
    length = header >> 16;
    trailer = (flags & HtcTrailer) ? Data[4] : 0;
    if (length > Bytes - HtcHeader || trailer > length || (flags & HtcBundle))
        return STATUS_DEVICE_PROTOCOL_ERROR;
    Data += HtcHeader;
    if (trailer) {
        status = ProcessHtcTrailer(c, Data + (length - trailer), trailer);
        if (!NT_SUCCESS(status))
            return status;
        length -= trailer;
    }
    if (!length)
        return STATUS_SUCCESS;
    if (endpoint != 0) {
        if (endpoint == c->WmiEndpoint)
            return WmiPacket(c, Data, length);
        if (endpoint == c->HttEndpoint && c->Scan) {
            ULONG word;

            if (length < sizeof(word))
                return STATUS_DEVICE_PROTOCOL_ERROR;
            word = Le32(Data);
            ++c->HttRxCount;
            c->HttLastRx = word & 0xff;
            if (c->HttLastRx == HttVersion && !c->HttVersionSeen) {
                c->HttVersionWord = word;
                c->HttVersionSeen = TRUE;
            }
            if (c->HttLastRx == HttPpduInd)
                ++c->HttPpduCount;
        }
        return STATUS_SUCCESS;
    }
    if (length < sizeof(ULONG))
        return STATUS_DEVICE_PROTOCOL_ERROR;
    message = Le32(Data);
    c->LastHtc = message & 0xffff;
    switch (c->LastHtc) {
    case HtcReady:
        if (length < 8)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        value = Le32(Data + 4);
        c->HtcCredits = message >> 16;
        c->HtcCreditSize = value & 0xffff;
        c->MaxEndpoints = (value >> 16) & 0xff;
        if (!c->HtcCredits || !c->HtcCreditSize)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        c->HtcBooted = TRUE;
        break;
    case HtcConnectResponse:
        if (length < 12 || !c->ExpectedService || message >> 16 != c->ExpectedService)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        value = Le32(Data + 4);
        c->LastConnectStatus = value & 0xff;
        responseEndpoint = (value >> 8) & 0xff;
        responseMax = value >> 16;
        if (c->LastConnectStatus || !responseEndpoint || responseEndpoint >= HtcMaxEndpoints || !responseMax)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        if (c->ExpectedService == HtcWmi) {
            c->WmiEndpoint = responseEndpoint;
            c->WmiMaxMessage = responseMax;
            c->WmiTxCredits = c->HtcCredits;
            c->WmiSeqNo = 0;
        } else {
            c->HttEndpoint = responseEndpoint;
            c->HttMaxMessage = responseMax;
        }
        if (c->WmiEndpoint == c->HttEndpoint)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        c->ExpectedService = 0;
        break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
PollRx(PEACH_CE *c, ULONG StatusIndex, PEACH_DMA *Slabs, ULONG *Count)
{
    PEACH_CE_RING *ring = &c->Ring[StatusIndex];
    PEACH_CE_RING *dest = &c->Ring[StatusIndex - 1];
    ULONG entries = CeLayout[StatusIndex].Entries;
    ULONG bufferBytes = CeLayout[StatusIndex].BufferBytes;
    ULONG writer, initial = ring->HostIndex;
    volatile ULONG *statusDesc = ring->Descriptors.Va;
    NTSTATUS status = DeviceIndex(c, StatusIndex, &writer);

    if (!NT_SUCCESS(status))
        return status;
    if ((writer + entries - initial) % entries > (dest->HostIndex + entries - initial) % entries)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    while (ring->HostIndex != writer) {
        ULONG slot = ring->HostIndex, lo = 0, hi = 0;
        ULONG bytes = statusDesc[slot * 4] >> 16;
        const UCHAR *data = RxBuffer(Slabs, bufferBytes, slot, &lo, &hi);

        if (!bytes || bytes > bufferBytes)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        status = HtcPacket(c, data, bytes);
        if (!NT_SUCCESS(status))
            return status;
        statusDesc[slot * 4] = 0;
        ring->HostIndex = (slot + 1) % entries;
        ++*Count;
        PostRx(c, StatusIndex - 1, Slabs);
    }
    if (initial != writer) {
        if (PeachMhiStopped(c->Device))
            return STATUS_CANCELLED;
        RingDoorbell(c, StatusIndex);
        RingDoorbell(c, StatusIndex - 1);
    }
    return STATUS_SUCCESS;
}

static VOID
DpMgmtFrame(PVOID Context, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi)
{
    PEACH_CE *c = Context;

    PeachScanDpFrame(c->Scan, Data, Bytes, Frequency, Rssi);
}

static VOID
DpDataFrame(PVOID context, const UCHAR *data, ULONG bytes, ULONG decap)
{
    PEACH_CE *c = context;
    PeachScanDpData(c->Scan, data, bytes, decap);
}

static NTSTATUS
PollCe(PEACH_CE *c)
{
    NTSTATUS status = PeachMhiControlPoll(c->Device);

    if (!NT_SUCCESS(status))
        return status;
    status = PollRx(c, Ce1Status, c->Rx1, &c->Rx1Count);
    if (NT_SUCCESS(status))
        status = PollRx(c, Ce2Status, c->Rx2, &c->Rx2Count);
    if (NT_SUCCESS(status) && c->Scan)
        status = PeachDpRxPoll(c->Dp, DpMgmtFrame, c);
    return status;
}

static NTSTATUS
WaitTxIdle(PEACH_CE *c, ULONG RingIndex, ULONG Index)
{
    ULONGLONG deadline = CeClock() + 10000000ULL;

    for (;;) {
        ULONG tail = 0;
        NTSTATUS status = DeviceIndex(c, RingIndex, &tail);

        if (!NT_SUCCESS(status))
            return status;
        if (tail == Index)
            return STATUS_SUCCESS;
        status = PollCe(c);
        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            return status;
        if (CeClock() >= deadline)
            return STATUS_IO_TIMEOUT;
        WaitTick(c);
    }
}

static NTSTATUS
SendHtcControl(PEACH_CE *c, const ULONG *Body, ULONG Bytes)
{
    PEACH_CE_RING *ring = &c->Ring[Ce0Source];
    ULONG index = ring->HostIndex;
    ULONG *data = c->ControlTx.Va;
    ULONG *desc = (ULONG *)ring->Descriptors.Va + index * 4;
    NTSTATUS status = WaitTxIdle(c, Ce0Source, index);

    if (!NT_SUCCESS(status))
        return status;
    if (PeachMhiStopped(c->Device))
        return STATUS_CANCELLED;
    data[0] = Bytes << 16;
    data[1] = 0;
    RtlCopyMemory(data + 2, Body, Bytes);
    desc[0] = c->ControlTx.Logical.LowPart;
    desc[1] = ((ULONG)c->ControlTx.Logical.HighPart & 0xffUL) | ((Bytes + HtcHeader) << 16);
    desc[2] = desc[3] = 0;
    ring->HostIndex = (index + 1) % CeLayout[Ce0Source].Entries;
    RingDoorbell(c, Ce0Source);
    return STATUS_SUCCESS;
}

static NTSTATUS
SendWmi(PEACH_CE *c, ULONG CmdId, const VOID *Payload, ULONG PayloadBytes)
{
    PEACH_CE_RING *ring = &c->Ring[Ce3Source];
    ULONG index = ring->HostIndex;
    ULONG wmiBytes = sizeof(ULONG) + PayloadBytes;
    ULONG totalBytes = HtcHeader + wmiBytes;
    ULONG credits = (totalBytes + c->HtcCreditSize - 1) / c->HtcCreditSize;
    ULONG *data = c->WmiTx.Va;
    ULONG *desc = (ULONG *)ring->Descriptors.Va + index * 4;
    ULONGLONG deadline = CeClock() + 30000000ULL;
    NTSTATUS status;

    if (!c->WmiEndpoint || !c->HtcCreditSize || (PayloadBytes % sizeof(ULONG)) ||
        totalBytes > PAGE_SIZE || wmiBytes > c->WmiMaxMessage)
        return STATUS_INVALID_BUFFER_SIZE;

    while (c->WmiTxCredits < credits) {
        status = PollCe(c);
        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            return status;
        if (CeClock() >= deadline)
            return STATUS_IO_TIMEOUT;
        WaitTick(c);
    }

    status = WaitTxIdle(c, Ce3Source, index);
    if (!NT_SUCCESS(status))
        return status;
    if (PeachMhiStopped(c->Device))
        return STATUS_CANCELLED;

    c->WmiTxCredits -= credits;
    ++c->WmiTxCount;
    c->LastWmiCmd = CmdId;

    data[0] = (c->WmiEndpoint & 0xffUL) | (HtcNeedCreditUpdate << 8) | (wmiBytes << 16);
    data[1] = (c->WmiSeqNo++ & 0xffUL) << 8;
    data[2] = CmdId & 0xffffffUL;
    RtlCopyMemory(data + 3, Payload, PayloadBytes);

    desc[0] = c->WmiTx.Logical.LowPart;
    desc[1] = ((ULONG)c->WmiTx.Logical.HighPart & 0xffUL) | (totalBytes << 16);
    desc[2] = c->WmiEndpoint & 0xffffUL;
    desc[3] = 0;
    ring->HostIndex = (index + 1) % CeLayout[Ce3Source].Entries;
    RingDoorbell(c, Ce3Source);
    return STATUS_SUCCESS;
}

typedef enum { WaitHtcReady, WaitConnection, WaitServiceReady, WaitFinalReady } PEACH_CE_WAIT;

static NTSTATUS
WaitCe(PEACH_CE *c, PEACH_CE_WAIT Stage, ULONG Ms)
{
    ULONGLONG deadline = CeClock() + Ms * 10000ULL;

    for (;;) {
        NTSTATUS status = PollCe(c);

        if (NT_SUCCESS(status)) {
            BOOLEAN ext = ServiceBit(c, WmiServiceExt2);
            BOOLEAN done = (Stage == WaitHtcReady && c->HtcBooted) ||
                           (Stage == WaitConnection && !c->ExpectedService) ||
                           (Stage == WaitServiceReady && c->BaseReady && c->ExtReady && (!ext || c->Ext2Ready)) ||
                           (Stage == WaitFinalReady && c->FinalReady);
            if (done)
                return STATUS_SUCCESS;
        } else if (status != STATUS_DEVICE_NOT_READY) {
            return status;
        }
        if (CeClock() >= deadline)
            return STATUS_IO_TIMEOUT;
        WaitTick(c);
    }
}

static NTSTATUS
Connect(PEACH_CE *c, ULONG Service)
{
    ULONG body[2];
    NTSTATUS status;

    c->ExpectedService = Service;
    body[0] = (Service << 16) | HtcConnect;
    body[1] = Service == HtcWmi ? min(c->HtcCredits, 255UL) << 8 : HtcNoCredit;
    status = SendHtcControl(c, body, sizeof(body));
    if (!NT_SUCCESS(status))
        return status;
    return WaitCe(c, WaitConnection, 5000);
}

static NTSTATUS
AllocateWmiHostMem(PEACH_CE *c, ULONG NumVdevs, ULONG NumPeers)
{
    ULONG i;

    for (i = 0; i < c->MemReqParsedCount; ++i) {
        const PEACH_WMI_MEM_REQ *req = &c->MemReqs[i];
        ULONG units = req->NumUnits;
        ULONGLONG remaining;

        if (!req->UnitSize)
            continue;
        if (req->NumUnitInfo & 1)
            units = NumVdevs;
        else if (req->NumUnitInfo & 2)
            units = NumPeers;
        if (!units)
            continue;
        remaining = (ULONGLONG)units * req->UnitSize;
        while (remaining) {
            ULONG chunkBytes = (ULONG)min(remaining, (ULONGLONG)WmiHostChunkBytesMax);
            ULONG allocBytes = (chunkBytes + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            PEACH_DMA *dma;
            NTSTATUS status;

            if (c->HostChunkCount >= WmiHostChunkMax)
                return STATUS_INSUFFICIENT_RESOURCES;
            if (PeachMhiStopped(c->Device))
                return STATUS_CANCELLED;
            dma = &c->HostMemDma[c->HostChunkCount];
            status = PeachAllocateDma(c->Device, dma, allocBytes);
            if (!NT_SUCCESS(status))
                return status;
            c->HostChunks[c->HostChunkCount].ReqId = req->ReqId;
            c->HostChunks[c->HostChunkCount].Address = dma->Logical.LowPart;
            c->HostChunks[c->HostChunkCount].Bytes = chunkBytes;
            c->HostMemBytes += allocBytes;
            ++c->HostChunkCount;
            remaining -= chunkBytes;
        }
    }
    return STATUS_SUCCESS;
}

static ULONG
CeQueryUlong(WDFKEY Key, PCWSTR Name)
{
    UNICODE_STRING u;
    ULONG v = 0;

    if (!Key)
        return 0;
    RtlInitUnicodeString(&u, Name);
    (void)WdfRegistryQueryULong(Key, &u, &v);
    return v;
}

static NTSTATUS
SendWmiInit(PEACH_CE *c)
{
    enum {
        NumVdevs = 4,
        NumPeers = 16,
        NumTids = 32,
        MaxBandToMac = 4,
        MaxInitBytes = sizeof(PEACH_WMI_INIT_CMD) + sizeof(PEACH_WMI_RESOURCE_CONFIG) +
                       sizeof(ULONG) + WmiHostChunkMax * sizeof(PEACH_WMI_HOST_MEM_CHUNK_TLV) +
                       16 + sizeof(ULONG) + MaxBandToMac * 16
    };
    UCHAR buffer[MaxInitBytes];
    PEACH_WMI_INIT_CMD *cmd = (PEACH_WMI_INIT_CMD *)buffer;
    PEACH_WMI_RESOURCE_CONFIG *cfg = (PEACH_WMI_RESOURCE_CONFIG *)(cmd + 1);
    ULONG *arrHdr = (ULONG *)(cfg + 1);
    PEACH_WMI_HOST_MEM_CHUNK_TLV *chunks = (PEACH_WMI_HOST_MEM_CHUNK_TLV *)(arrHdr + 1);
    ULONG chains = (c->RfChains && c->RfChains <= 8) ? ((1UL << c->RfChains) - 1) : 3;
    ULONG peerMetaVer = ServiceBit(c, WmiServicePeerMetadataV1ab) ? 2 : 0;
    ULONG w5Vdevs = CeQueryUlong(c->Key, L"W5InitVdevs");
    ULONG w5HostSvc = CeQueryUlong(c->Key, L"W5InitHostSvc");
    ULONG w5Flags2 = CeQueryUlong(c->Key, L"W5InitFlags2");
    ULONG w5BandToMac = CeQueryUlong(c->Key, L"W5InitBandToMac");
    ULONG payloadBytes, i;

    RtlZeroMemory(buffer, sizeof(*cmd) + sizeof(*cfg) + sizeof(ULONG));
    cmd->TlvHeader = WmiTlvHdr(WmiTagInitCmd, sizeof(*cmd) - sizeof(ULONG));
    cmd->NumHostMemChunks = c->HostChunkCount;

    cfg->TlvHeader = WmiTlvHdr(WmiTagResourceConfig, sizeof(*cfg) - sizeof(ULONG));
    cfg->NumVdevs = w5Vdevs ? 5UL : NumVdevs; // ref/peach_v2/etc_WCNSS_qcom_cfg.ini:38 (gNumVdevs=5)
    cfg->NumPeers = NumPeers;
    cfg->NumOffloadPeers = 3;
    cfg->NumOffloadReorderBuffs = 3;
    cfg->NumPeerKeys = 2;
    cfg->NumTids = NumTids;
    cfg->AstSkidLimit = 16;
    cfg->TxChainMask = chains;
    cfg->RxChainMask = chains;
    cfg->RxTimeoutPri[0] = 100;
    cfg->RxTimeoutPri[1] = 100;
    cfg->RxTimeoutPri[2] = 100;
    cfg->RxTimeoutPri[3] = 40;
    cfg->RxDecapMode = 1; // NATIVE_WIFI
    cfg->ScanMaxPendingReq = 4;
    cfg->BmissOffloadMaxVdev = 3;
    cfg->RoamOffloadMaxVdev = 3;
    cfg->RoamOffloadMaxApProfiles = 8;
    cfg->TxDbgLogSize = 1024;
    cfg->VowConfig = 0;
    cfg->GtkOffloadMaxVdev = 2;
    cfg->NumMsduDesc = 0x400;
    cfg->MaxFragEntries = 0x0a;
    cfg->NumTdlsVdevs = 1;
    cfg->NumTdlsConnTableEntries = 8;
    cfg->BeaconTxOffloadMaxVdev = 2;
    cfg->NumMulticastFilterEntries = 0x20;
    cfg->NumWowFilters = 0x16;
    cfg->Flag1 = (1UL << 5) | (1UL << 18); // BSS_CHANNEL_INFO_64 | ACK_RSSI
    cfg->UsePdevId = 1;
    cfg->PeerMapUnmapVersion = 1;
    cfg->Flags2 = (1UL << 9) | ((peerMetaVer & 0x3UL) << 4);
    if (ServiceBit(c, WmiServiceRegCcExt))
        cfg->HostServiceFlags = 1UL << 4;
    if (w5HostSvc)
        cfg->HostServiceFlags |= (1UL << 1) | (1UL << 5); // init_cmd_send_tlv (0x13c774, 0x13c824)
    if (w5Flags2)
        cfg->Flags2 |= (1UL << 6) | (1UL << 7); // init_cmd_send_tlv (0x13c7a4, 0x13c7b8)
    SaveUlong(c, L"W5InitVdevsSent", w5Vdevs ? 1UL : 0UL);
    SaveUlong(c, L"W5InitHostSvcSent", w5HostSvc ? 1UL : 0UL);
    SaveUlong(c, L"W5InitFlags2Sent", w5Flags2 ? 1UL : 0UL);
    SaveUlong(c, L"W5InitHostSvcFlags", cfg->HostServiceFlags);
    SaveUlong(c, L"W5InitFlags2Value", cfg->Flags2); // was "W5InitFlags2" = the switch itself -> self-arming hang (2026-12-06)

    *arrHdr = WmiTlvHdr(WmiArrayStruct, c->HostChunkCount * sizeof(*chunks));
    for (i = 0; i < c->HostChunkCount; ++i) {
        chunks[i].TlvHeader = WmiTlvHdr(WmiTagHostMemChunk, sizeof(*chunks) - sizeof(ULONG));
        chunks[i].ReqId = c->HostChunks[i].ReqId;
        chunks[i].Ptr = c->HostChunks[i].Address;
        chunks[i].Size = c->HostChunks[i].Bytes;
    }

    if (c->HostChunkCount) {
        c->HostMemPublished = TRUE;
        c->Published = TRUE;
        c->Device->Bhi.Retained = TRUE;
        KeMemoryBarrier();
    }
    payloadBytes = sizeof(*cmd) + sizeof(*cfg) + sizeof(ULONG) + c->HostChunkCount * sizeof(*chunks);
    SaveUlong(c, L"W5BandToMacSent", 0);
    SaveUlong(c, L"W5BandToMacCount", 0);
    SaveUlong(c, L"W5BandToMacHwMode", 0);
    if (w5BandToMac) {
        // qca_cld3_peach_v2.ko init_cmd_send_tlv (0x13cba4..0x13ccf4) + init_deinit_derive_band_to_mac_param (0x934bc)
        // Appends wmi_pdev_set_hw_mode_cmd_fixed_param (0x203, len 12) + WmiArrayStruct (0x12) of wmi_pdev_band_to_mac (0x24b, len 12)
        ULONG hwModeId = 0, btmCount = 0;
        ULONG low2 = 2412, high2 = 2484, low5 = 4900, high5 = 5925;
        ULONG *tail = (ULONG *)(buffer + payloadBytes);

        for (i = 0; i < c->HwModeCount; ++i) {
            if (c->HwModes[i].HwModeId == 5) { hwModeId = 5; break; }
            if (c->HwModes[i].HwModeId == 1) hwModeId = 1;
        }
        if (c->RegCapCount) {
            if (c->RegCaps[0].Low2Ghz && c->RegCaps[0].High2Ghz) {
                low2 = c->RegCaps[0].Low2Ghz;
                high2 = c->RegCaps[0].High2Ghz;
            }
            if (c->RegCaps[0].Low5Ghz && c->RegCaps[0].High5Ghz) {
                low5 = c->RegCaps[0].Low5Ghz;
                high5 = c->RegCaps[0].High5Ghz;
            }
        }
        tail[0] = WmiTlvHdr(0x203, 12);
        tail[1] = 0; // pdev_id
        tail[2] = hwModeId;
        tail[4] = WmiTlvHdr(WmiArrayStruct, 0);
        for (i = 0; i < c->MacPhyCount && btmCount < MaxBandToMac; ++i) {
            const PEACH_WMI_MAC_PHY *mp = &c->MacPhyCaps[i];
            ULONG *ent;
            if (mp->HwModeId != hwModeId) continue;
            ent = tail + 5 + btmCount * 4;
            ent[0] = WmiTlvHdr(0x24b, 12);
            ent[1] = mp->PdevId;
            if ((mp->SupportedBands & 3) == 3) {
                ent[2] = low2; ent[3] = high5;
            } else if (mp->SupportedBands & 2) {
                ent[2] = low5; ent[3] = high5;
            } else {
                ent[2] = low2; ent[3] = high2;
            }
            ++btmCount;
        }
        if (!btmCount) {
            ULONG *e0 = tail + 5;
            ULONG *e1 = tail + 9;
            e0[0] = WmiTlvHdr(0x24b, 12); e0[1] = 0; e0[2] = low2; e0[3] = high2;
            e1[0] = WmiTlvHdr(0x24b, 12); e1[1] = 1; e1[2] = low5; e1[3] = high5;
            btmCount = 2;
        }
        tail[3] = btmCount;
        tail[4] = WmiTlvHdr(WmiArrayStruct, btmCount * 16);
        payloadBytes += 20 + btmCount * 16;
        SaveUlong(c, L"W5BandToMacSent", 1);
        SaveUlong(c, L"W5BandToMacCount", btmCount);
        SaveUlong(c, L"W5BandToMacHwMode", hwModeId);
    }
    return SendWmi(c, WmiInitCmdId, buffer, payloadBytes);
}

static VOID
ReportCe(PEACH_CE *c, PCWSTR Phase, NTSTATUS Status)
{
    UNICODE_STRING phase;

    RtlInitUnicodeString(&phase, Phase);
    Save(c, L"WmiPhase", REG_SZ, phase.Buffer, phase.Length + sizeof(WCHAR));
    SaveUlong(c, L"WmiNtStatus", (ULONG)Status);
}

static NTSTATUS
ScanSend(PVOID Context, ULONG Cmd, const VOID *Payload, ULONG Bytes)
{
    PEACH_CE *c = Context;
    NTSTATUS status = SendWmi(c, Cmd, Payload, Bytes);
    if (Cmd == 0x5009 && NT_SUCCESS(status)) {
        status = WaitTxIdle(c, Ce3Source, c->Ring[Ce3Source].HostIndex);
        if (NT_SUCCESS(status))
            RtlSecureZeroMemory(c->WmiTx.Va, c->WmiTx.Size);
    }
    return status;
}

static NTSTATUS
ScanPoll(PVOID Context)
{
    return PollCe(Context);
}

static NTSTATUS
ScanDataTxInner(PVOID context, ULONG vdev, const UCHAR *data, ULONG bytes)
{
    PEACH_CE *c = context;
    ULONGLONG deadline = CeClock() + 25000000ULL;
    NTSTATUS status;
    // owner 0.20.0.10: link-mode frames may hold every slot; wait for one instead of failing
    while ((status = PeachDpTxEthernet(c->Dp, vdev, data, bytes)) == STATUS_DEVICE_BUSY && CeClock() < deadline) {
        status = PollCe(c);
        if (!NT_SUCCESS(status))
            return status;
        WaitTick(c);
    }
    while (NT_SUCCESS(status) && PeachDpTxState(c->Dp) == STATUS_PENDING) {
        status = PollCe(c);
        if (!NT_SUCCESS(status))
            return status;
        if (CeClock() >= deadline)
            return STATUS_IO_TIMEOUT;
        WaitTick(c);
    }
    return NT_SUCCESS(status) ? PeachDpTxState(c->Dp) : status;
}

// owner 0.20.0.2: log the first 16 data TX (class/ethertype/proto/port/length/status/completion), no addresses.
static NTSTATUS
ScanDataTx(PVOID context, ULONG vdev, const UCHAR *data, ULONG bytes)
{
    PEACH_CE *c = context;
    ULONGLONG start = CeClock();
    NTSTATUS status = ScanDataTxInner(context, vdev, data, bytes);
    { // owner 0.20.0.9: failure histogram + completion latency
        ULONG info = 0, w3 = 0, lat = (ULONG)((CeClock() - start) / 1000), *h = c->TxHist;
        PeachDpLastTxWords(c->Dp, &info, &w3);
        h[40] += lat;
        if (lat > h[41]) h[41] = lat;
        ++h[42];
        if (NT_SUCCESS(status)) ++h[37];
        else if (status == STATUS_IO_TIMEOUT) ++h[0];
        else if (status == STATUS_DEVICE_BUSY) ++h[1];
        else if (status == STATUS_DEVICE_NOT_READY) ++h[2];
        else if (status != STATUS_IO_DEVICE_ERROR) ++h[3];
        else if ((info & 7) == 0) ++h[4 + ((info >> 13) & 15)];
        else if ((info & 7) == 3) ++h[20 + ((info >> 13) & 15)];
        else ++h[36];
        if (!NT_SUCCESS(status)) {
            h[38] = info; h[39] = w3;
            if (bytes && !(data[0] & 1)) ++h[43];
        }
        if (!(h[42] & 63))
            Save(c, L"LinkTxHist", REG_BINARY, h, sizeof(c->TxHist));
    }
    if (c->TxLogCount < 48 && bytes >= 14) {
        ULONG *e = c->TxLog[c->TxLogCount++], type = (data[12] << 8) | data[13], proto = 0, port = 0;
        ULONG cls = !(data[0] & 1) ? 0 : (data[0] == 0xff ? 1 : 2);
        if (type == 0x0800 && bytes >= 14 + 24) {
            proto = data[23];
            if (proto == 17 || proto == 6)
                port = (data[14 + (data[14] & 15) * 4 + 2] << 8) | data[14 + (data[14] & 15) * 4 + 3];
        } else if (type == 0x86dd && bytes >= 14 + 40) {
            proto = data[20];
        }
        e[0] = (type << 16) | (cls << 8) | proto;
        e[1] = (port << 16) | bytes;
        e[2] = (ULONG)status;
        PeachDpLastTxWords(c->Dp, &e[3], &e[4]);
        e[4] |= (vdev >> 8) & 15; // low nibble: encrypt type used (word3 low bits are unused flags)
        Save(c, L"LinkTxLog", REG_BINARY, c->TxLog, c->TxLogCount * sizeof(c->TxLog[0]));
    }
    return status;
}

// owner 0.20.0.10: link mode TX, no wait. LinkTxHist [44..47] = dp ok, fail, max inflight, busy mask; the
// failure reason histogram from completions goes to [4..35].
static NTSTATUS
ScanDataTxAsync(PVOID context, ULONG vdev, const UCHAR *data, ULONG bytes)
{
    PEACH_CE *c = context;
    NTSTATUS status = PeachDpTxEthernet(c->Dp, vdev, data, bytes);
    ULONG *h = c->TxHist;
    if (status == STATUS_DEVICE_BUSY)
        ++h[1];
    else if (status == STATUS_DEVICE_NOT_READY)
        ++h[2];
    else if (!NT_SUCCESS(status))
        ++h[3];
    else if (!(++h[42] & 255)) {
        ULONG k[36];
        PeachDpTxCounters(c->Dp, k);
        h[37] = k[0];
        RtlCopyMemory(h + 4, k + 4, 32 * sizeof(ULONG));
        RtlCopyMemory(h + 44, k, 4 * sizeof(ULONG));
        Save(c, L"LinkTxHist", REG_BINARY, h, sizeof(c->TxHist));
    }
    return status;
}

static ULONG
ScanTxBusy(PVOID Context)
{
    ULONG k[36];
    PeachDpTxCounters(((PEACH_CE *)Context)->Dp, k);
    return k[3];
}

static VOID
ScanStats(PVOID Context)
{
    PEACH_CE *c = Context;
    PEACH_HTT_RX_STATS rx;
    ULONG k[36];
    PeachDpRxStats(c->Dp, &rx);
    Save(c, L"HttRxStats", REG_BINARY, &rx, sizeof(rx));
    Save(c, L"HttRxDiag", REG_BINARY, PeachDpRxDiag(c->Dp), sizeof(PEACH_RX_DIAG) * PEACH_RX_DIAG_RINGS);
    Save(c, L"HttRxDmaReasons", REG_BINARY, PeachDpRxReasons(c->Dp), sizeof(ULONG) * 36);
    PeachDpTxCounters(c->Dp, k);
    Save(c, L"DpTxCounters", REG_BINARY, k, sizeof(k));
}

static VOID
ScanWait(PVOID Context)
{
    WaitTick(Context);
}

static ULONG
StreamCount(ULONG mask)
{
    ULONG count = 0;

    while (mask) {
        mask &= mask - 1;
        ++count;
    }
    return min(count, 2UL); // Peach v2 has two RF chains.
}

static NTSTATUS
SendHtt(PEACH_CE *c, const ULONG *Body, ULONG Bytes)
{
    PEACH_CE_RING *ring = &c->Ring[Ce4Source];
    ULONG index = ring->HostIndex, *data = c->HttTx.Va;
    ULONG *desc = (ULONG *)ring->Descriptors.Va + index * 4;
    ULONG total = HtcHeader + Bytes;
    NTSTATUS status;

    if (!c->HttEndpoint || !Bytes || Bytes > c->HttMaxMessage || total > HttControlCeLimit)
        return STATUS_INVALID_BUFFER_SIZE;
    status = WaitTxIdle(c, Ce4Source, index);
    if (!NT_SUCCESS(status))
        return status;
    if (PeachMhiStopped(c->Device))
        return STATUS_CANCELLED;
    data[0] = c->HttEndpoint | (Bytes << 16);
    data[1] = (c->HttTxCount & 0xffUL) << 8;
    RtlCopyMemory(data + 2, Body, Bytes);
    desc[0] = c->HttTx.Logical.LowPart;
    desc[1] = ((ULONG)c->HttTx.Logical.HighPart & 0xffUL) | (total << 16);
    desc[2] = c->HttEndpoint;
    desc[3] = 0;
    c->HttLastTx = Body[0] & 0xff;
    ++c->HttTxCount;
    ring->HostIndex = (index + 1) % CeLayout[Ce4Source].Entries;
    RingDoorbell(c, Ce4Source);
    return STATUS_SUCCESS;
}

static NTSTATUS
WaitHttVersion(PEACH_CE *c)
{
    ULONGLONG deadline = CeClock() + 30000000ULL;

    while (!c->HttVersionSeen) {
        NTSTATUS status = PollCe(c);

        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            return status;
        if (c->HttVersionSeen)
            break;
        if (CeClock() >= deadline)
            return STATUS_IO_TIMEOUT;
        WaitTick(c);
    }
    return ((c->HttVersionWord >> 16) & 0xff) == HttVersionMajor ?
           STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

static NTSTATUS
ConfigureHttRings(PEACH_CE *c)
{
    ULONG i;
    NTSTATUS status = PeachDpRxPrepare(c->Dp, c->HttRings);

    if (!NT_SUCCESS(status))
        return status;
    PeachDpRxPublish(c->Dp);
    for (i = 0; i < RTL_NUMBER_OF(c->HttRings); ++i) {
        const PEACH_HTT_RX_RING *ring = &c->HttRings[i];
        ULONG req[13] = {0};

        req[0] = HttSrngSetup | (ring->PdevId << 8) | (ring->HttId << 16) | (ring->Type << 24);
        req[1] = ring->Base;
        req[3] = ring->Entries * ring->EntryWords | (ring->EntryWords << 16);
        if (ring->Type == 1)
            req[3] |= 1UL << 25;
        req[4] = ring->Head;
        req[6] = ring->Tail;
        status = SendHtt(c, req, sizeof(req)); // MSI words and response_required remain zero.
        if (!NT_SUCCESS(status))
            return status;
        ++c->HttSetupCount;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
ConfigureHttFilters(PEACH_CE *c)
{
    UNICODE_STRING name;
    ULONG mac;

    if (c->Key) {
        RtlInitUnicodeString(&name, L"HttMgmtMirror");
        (void)WdfRegistryQueryULong(c->Key, &name, &c->HttMirror);
    }
    for (mac = 0; mac < 2; ++mac) {
        ULONG filter[17] = {0};
        ULONG ppdu = HttPpduCfg | (1UL << (9 + mac)) | (0xe67UL << 16);
        NTSTATUS status;

        filter[0] = HttRxFilter | ((mac + 1) << 8) | (1UL << 26) | (1UL << 28);
        filter[1] = 2048;
        filter[4] = 1UL << 24; // BAR.
        filter[5] = (1UL << 18) | (1UL << 21) | (1UL << 24);
        filter[5] |= (1UL << 19) | (1UL << 22) | (1UL << 25); // owner 0.19.0.2: FP/MD/MO UCAST data (EAPOL M1 is unicast)
        filter[6] = 0x0d; // MPDU start, packet, MSDU end.
        if (c->HttMirror == 1) {
            // Filter-pass and monitor-other probe responses and beacons.
            filter[2] = (5UL << 15) | (5UL << 24);
            filter[6] |= 1UL << 5; // RX header.
        }
        filter[7] = PeachRxPayloadOffset | (PeachRxHeaderOffset << 16);
        filter[8] = PeachRxMpduOffset << 16;
        status = SendHtt(c, filter, sizeof(filter));
        if (!NT_SUCCESS(status))
            return status;
        ++c->HttFilterCount;
        status = SendHtt(c, &ppdu, sizeof(ppdu));
        if (!NT_SUCCESS(status))
            return status;
        ++c->HttPpduCfgCount;
    }
    return WaitTxIdle(c, Ce4Source, c->Ring[Ce4Source].HostIndex);
}

static NTSTATUS
ScanPrepareRx(PVOID Context)
{
    PEACH_CE *c = Context;
    const ULONG version[2] = { HttVersion, 0x00020405 };
    NTSTATUS status = PeachAllocateDma(c->Device, &c->HttTx, PAGE_SIZE);

    if (NT_SUCCESS(status))
        status = SendHtt(c, version, sizeof(version));
    if (NT_SUCCESS(status))
        status = WaitHttVersion(c);
    if (NT_SUCCESS(status))
        status = ConfigureHttRings(c);
    if (NT_SUCCESS(status))
        status = ConfigureHttFilters(c);
    SaveUlong(c, L"HttSetupStatus", (ULONG)status);
    return status;
}

static NTSTATUS
ScanAfterReady(PEACH_CE *c)
{
    PEACH_SCAN_CAPS caps = {0};
    ULONG i, maskSeen[2] = {0};

    if (!c->MacValid)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    RtlCopyMemory(caps.Mac, c->Mac, sizeof(caps.Mac));
    caps.MaxScanChannels = c->MaxScanChannels ? c->MaxScanChannels : 64;
    caps.SyncDelete = (c->ServiceBitmap[92 / 32] & (1UL << (92 % 32))) != 0;
    caps.RssiDbm = (c->ServiceBitmap[178 / 32] & (1UL << (178 % 32))) != 0;
    for (i = 0; i < c->HwModeCount; ++i)
        if (c->HwModes[i].HwModeId == 1 || c->HwModes[i].HwModeId == 4 || c->HwModes[i].HwModeId == 5)
            caps.Dbs = TRUE; // owner 0.12.0.1: Peach lists SINGLE(0) + DBS_OR_SBS(5); ath12k sends DBS for single_pdev_only
    for (i = 0; i < c->MacPhyCount; ++i) {
        const PEACH_WMI_MAC_PHY *phy = &c->MacPhyCaps[i];

        if (phy->HwModeId == 0 || phy->HwModeId == 1 || phy->HwModeId == 4 || phy->HwModeId == 5) {
            ULONG mode = phy->HwModeId != 0, band;
            for (band = 0; band < 2; ++band) {
                ULONG *m = &caps.AntennaMasks[mode][band * 2];
                ULONG tx = band ? phy->Tx5G : phy->Tx2G;
                ULONG rx = band ? phy->Rx5G : phy->Rx2G;
                if (!(phy->SupportedBands & (1UL << band)))
                    continue;
                if (maskSeen[mode] & (1UL << band)) {
                    m[0] &= tx;
                    m[1] &= rx;
                } else {
                    m[0] = tx;
                    m[1] = rx;
                    maskSeen[mode] |= 1UL << band;
                }
            }
        }
        if (phy->HwModeId != 1 && phy->HwModeId != 4 && phy->HwModeId != 5)
            continue; // owner 0.12.0.1
        if (phy->SupportedBands & 1) {
            caps.Tx2G = max(caps.Tx2G, StreamCount(phy->Tx2G));
            caps.Rx2G = max(caps.Rx2G, StreamCount(phy->Rx2G));
            caps.ChainMasks[0] |= phy->Tx2G;
            caps.ChainMasks[1] |= phy->Rx2G;
        }
        if (phy->SupportedBands & 2) {
            caps.Tx5G = max(caps.Tx5G, StreamCount(phy->Tx5G));
            caps.Rx5G = max(caps.Rx5G, StreamCount(phy->Rx5G));
            caps.ChainMasks[2] |= phy->Tx5G;
            caps.ChainMasks[3] |= phy->Rx5G;
        }
    }
    if (c->Device->Mode >= PeachConnect)
        PeachDpSetDataRx(c->Dp, DpDataFrame);
    return PeachScanRun(c->Scan, &caps);
}

NTSTATUS
PeachWmiBoot(PEACH_DEVICE *p, WDFKEY Key)
{
    PEACH_CE *c = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*c), 'ecPN');
    static const ULONG setup[3] = { HtcSetupEx, 0, 0 };
    PCWSTR phase = L"wmi-ce-allocate";
    NTSTATUS status, scanStatus = STATUS_SUCCESS;
    ULONG i;

    if (!c)
        return STATUS_INSUFFICIENT_RESOURCES;
    c->Device = p;
    c->Key = Key;
    c->InitStatus = MAXULONG;
    SaveUlong(c, L"WmiSchema", 11);
    ReportCe(c, phase, STATUS_PENDING);
    if (p->Mode >= PeachConnect && Key) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, L"WmiFrames");
        (void)WdfRegistryRemoveValue(Key, &name);
    }
    if (p->Mode >= PeachScan) {
        PEACH_SCAN_IO io = { p, Key, c, ScanSend, ScanPoll, ScanWait, ScanPrepareRx, ScanDataTx, ScanDataTxAsync, ScanTxBusy, ScanStats };

        SaveUlong(c, L"HttSetupStatus", (ULONG)STATUS_DEVICE_NOT_READY);
        c->Scan = PeachScanCreate(&io);
        if (!c->Scan) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
    }
    status = AllocateRings(c);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-ce-program";
    ReportCe(c, phase, STATUS_PENDING);
    status = WaitForM0(c);
    if (!NT_SUCCESS(status))
        goto done;
    status = ProgramCe(c);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-dp-common";
    ReportCe(c, phase, STATUS_PENDING);
    status = PeachDpInitCommon(c->Dp, &c->DpLastReg, &c->DpLastRingId, &c->CmemBaseUsed);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-htc-ready";
    ReportCe(c, phase, STATUS_PENDING);
    status = WaitCe(c, WaitHtcReady, 5000);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-htc-connect-htt";
    ReportCe(c, phase, STATUS_PENDING);
    status = Connect(c, HtcHtt);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-htc-connect-wmi";
    ReportCe(c, phase, STATUS_PENDING);
    status = Connect(c, HtcWmi);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-htc-setup";
    ReportCe(c, phase, STATUS_PENDING);
    status = SendHtcControl(c, setup, sizeof(setup));
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-service-ready";
    ReportCe(c, phase, STATUS_PENDING);
    status = WaitCe(c, WaitServiceReady, 5000);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-dp-reo-setup";
    ReportCe(c, phase, STATUS_PENDING);
    status = PeachDpInitPdev(c->Dp, &c->DpLastReg, &c->DpLastRingId);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-host-mem";
    ReportCe(c, phase, STATUS_PENDING);
    status = AllocateWmiHostMem(c, CeQueryUlong(c->Key, L"W5InitVdevs") ? 5UL : 4UL, 16);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-init-send";
    ReportCe(c, phase, STATUS_PENDING);
    status = SendWmiInit(c);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"wmi-wait-ready";
    ReportCe(c, phase, STATUS_PENDING);
    status = WaitCe(c, WaitFinalReady, 10000);
    if (NT_SUCCESS(status)) {
        ULONG w5Sbs = 0;
        phase = L"wmi-ready";
        SaveUlong(c, L"W5FeatureSetSent", 0);
        SaveUlong(c, L"W5FeatureSetStatus", (ULONG)STATUS_NOT_SUPPORTED);
        if (c->Key) {
            UNICODE_STRING name;
            RtlInitUnicodeString(&name, L"W5Sbs");
            (void)WdfRegistryQueryULong(c->Key, &name, &w5Sbs);
        }
        if (w5Sbs) {
            // qca_cld3_peach_v2.ko wma_rx_ready_event (0x3b17e4..0x3b1a3c) -> feature_set_cmd_send_tlv (0x14795c, cmd_id 0x404d)
            // TLV 0x456 (len 0) + ARRAY_UINT32 (0x10, 6 dwords = 24B), feature_mask[0] bit 5 (0x20) = enable_sbs=1
            const ULONG feat[8] = { WmiTlvHdr(0x456, 0), WmiTlvHdr(0x10, 6 * sizeof(ULONG)), 0x20UL, 0, 0, 0, 0, 0 };
            NTSTATUS fst = SendWmi(c, 0x404d, feat, sizeof(feat));
            SaveUlong(c, L"W5FeatureSetSent", 1);
            SaveUlong(c, L"W5FeatureSetStatus", (ULONG)fst);
        }
        if (c->Scan) {
            ReportCe(c, phase, STATUS_SUCCESS);
            scanStatus = ScanAfterReady(c);
        }
    }

done:
    PeachScanRelease(c->Scan, NT_SUCCESS(status) ? scanStatus : status);
    if (p->Mode >= PeachScan) {
        PEACH_HTT_RX_STATS rx;

        PeachDpRxStats(c->Dp, &rx);
        SaveUlong(c, L"HttTxCount", c->HttTxCount);
        SaveUlong(c, L"HttRxCount", c->HttRxCount);
        SaveUlong(c, L"HttLastTx", c->HttLastTx);
        SaveUlong(c, L"HttLastRx", c->HttLastRx);
        SaveUlong(c, L"HttVersionSeen", c->HttVersionSeen);
        SaveUlong(c, L"HttVersionWord", c->HttVersionWord);
        SaveUlong(c, L"HttVersionMajor", (c->HttVersionWord >> 16) & 0xff);
        SaveUlong(c, L"HttVersionMinor", (c->HttVersionWord >> 8) & 0xff);
        SaveUlong(c, L"HttRingsSent", c->HttSetupCount);
        SaveUlong(c, L"HttFiltersSent", c->HttFilterCount);
        SaveUlong(c, L"HttPpduConfigsSent", c->HttPpduCfgCount);
        SaveUlong(c, L"HttPpduIndications", c->HttPpduCount);
        SaveUlong(c, L"HttMgmtMirrorEffective", c->HttMirror == 1);
        Save(c, L"HttRxStats", REG_BINARY, &rx, sizeof(rx));
        if (c->Dp) {
            Save(c, L"HttRxDiag", REG_BINARY, PeachDpRxDiag(c->Dp), sizeof(PEACH_RX_DIAG) * PEACH_RX_DIAG_RINGS);
            { ULONG n; const ULONG *cur = PeachDpRingCursors(c->Dp, &n); // owner 0.19.0.2
              Save(c, L"DpRingCursors", REG_BINARY, (PVOID)cur, n * sizeof(ULONG));
              cur = PeachDpRxLast(c->Dp, &n); if (n) Save(c, L"DpRxLast", REG_BINARY, (PVOID)cur, n);
              cur = PeachDpTxLast(c->Dp, &n); if (n) Save(c, L"DpTxLast", REG_BINARY, (PVOID)cur, n);
              cur = PeachDpWbmLast(c->Dp, &n); if (n) Save(c, L"DpWbmLast", REG_BINARY, (PVOID)cur, n); }
            Save(c, L"HttRxLinkLayout", REG_BINARY, PeachDpRxLinkLayout(c->Dp), sizeof(ULONG) * 4);
            Save(c, L"HttRxDmaReasons", REG_BINARY, PeachDpRxReasons(c->Dp), sizeof(ULONG) * 36);
        }
        Save(c, L"HttRxRings", REG_BINARY, c->HttRings, sizeof(c->HttRings));
        if (!c->HttTxCount)
            PeachFreeDma(p, &c->HttTx);
    }
    if (c->WindowSelected && !PeachMhiStopped(p) && status != STATUS_DEVICE_NOT_CONNECTED &&
        ReadReg(c, WindowSelect) != MAXULONG) {
        WriteReg(c, WindowSelect, c->SavedWindow);
        (void)ReadReg(c, WindowSelect);
    }
    {
        BOOLEAN dpPublished = PeachDpPublished(c->Dp);

        if (c->Published || dpPublished) {
            // The chip may still have queued RX transfers or SRNG pointer writes.
            p->Bhi.Retained = TRUE;
        } else {
            PeachFreeDma(p, &c->Pointers);
            PeachFreeDma(p, &c->ControlTx);
            PeachFreeDma(p, &c->WmiTx);
            for (i = 0; i < CeRingCount; ++i)
                PeachFreeDma(p, &c->Ring[i].Descriptors);
            for (i = 0; i < RTL_NUMBER_OF(c->Rx1); ++i)
                PeachFreeDma(p, &c->Rx1[i]);
            for (i = 0; i < RTL_NUMBER_OF(c->Rx2); ++i)
                PeachFreeDma(p, &c->Rx2[i]);
        }
        if (!c->HostMemPublished) {
            for (i = 0; i < c->HostChunkCount; ++i)
                PeachFreeDma(p, &c->HostMemDma[i]);
        }
        PeachDpCleanup(c->Dp);
        c->Dp = NULL;

        SaveUlong(c, L"WmiDmaPinned", c->Published || dpPublished);
        SaveUlong(c, L"WmiDpPublished", dpPublished);
    }
    SaveUlong(c, L"WmiDpLastReg", c->DpLastReg);
    SaveUlong(c, L"WmiDpLastRingId", c->DpLastRingId);
    SaveUlong(c, L"WmiCmemBaseUsed", c->CmemBaseUsed);
    SaveUlong(c, L"WmiCeWindow", c->WindowReadback);
    SaveUlong(c, L"WmiCeLastRing", c->LastRing);
    SaveUlong(c, L"WmiCeLastPointer", c->LastPointer);
    SaveUlong(c, L"WmiCe1Rx", c->Rx1Count);
    SaveUlong(c, L"WmiCe2Rx", c->Rx2Count);
    SaveUlong(c, L"WmiHtcLast", c->LastHtc);
    SaveUlong(c, L"WmiHtcCredits", c->HtcCredits);
    SaveUlong(c, L"WmiHtcCreditSize", c->HtcCreditSize);
    SaveUlong(c, L"WmiHtcMaxEndpoints", c->MaxEndpoints);
    SaveUlong(c, L"WmiHtcConnectResult", c->LastConnectStatus);
    SaveUlong(c, L"WmiHtcEndpoint", c->WmiEndpoint);
    SaveUlong(c, L"WmiHttEndpoint", c->HttEndpoint);
    SaveUlong(c, L"WmiHtcMaxMessage", c->WmiMaxMessage);
    SaveUlong(c, L"WmiHttMaxMessage", c->HttMaxMessage);
    SaveUlong(c, L"WmiTxCredits", c->WmiTxCredits);
    SaveUlong(c, L"WmiTxCount", c->WmiTxCount);
    SaveUlong(c, L"WmiLastCmd", c->LastWmiCmd);
    SaveUlong(c, L"WmiCreditReports", c->WmiCreditReports);
    SaveUlong(c, L"WmiLastEvent", c->LastWmi);
    SaveUlong(c, L"WmiEventCount", c->FramesSeen);
    SaveUlong(c, L"WmiBaseServiceReady", c->BaseReady);
    SaveUlong(c, L"WmiServiceReadyExt", c->ExtReady);
    SaveUlong(c, L"WmiServiceReadyExt2", c->Ext2Ready);
    SaveUlong(c, L"WmiFinalReady", c->FinalReady);
    SaveUlong(c, L"WmiInitStatus", c->InitStatus);
    SaveUlong(c, L"WmiMacValid", c->MacValid);
    SaveUlong(c, L"WmiPhyCaps", c->PhyCaps);
    SaveUlong(c, L"WmiRfChains", c->RfChains);
    SaveUlong(c, L"WmiNumPhys", c->NumPhys);
    SaveUlong(c, L"WmiNumHwModes", c->NumModes);
    SaveUlong(c, L"WmiHostMemRequests", c->NumMemReqs);
    SaveUlong(c, L"WmiHostMemParsed", c->MemReqParsedCount);
    SaveUlong(c, L"WmiHostMemChunks", c->HostChunkCount);
    SaveUlong(c, L"WmiHostMemBytes", c->HostMemBytes);
    SaveUlong(c, L"WmiMaxTxMsduDesc", c->MaxTxMsdu);
    SaveUlong(c, L"WmiMaxFragmentEntries", c->MaxFrag);
    SaveUlong(c, L"WmiMaxMsduqPerTid", c->MaxMsduqPerTid);
    SaveUlong(c, L"WmiDefaultMsduqPerTid", c->DefaultMsduqPerTid);
    SaveUlong(c, L"WmiRegDbVersion", c->RegDbVersion);
    SaveUlong(c, L"WmiMaxSupportedMacs", c->MaxSupportedMacs);
    SaveUlong(c, L"WmiTxRxChainMask", c->TxRxChains);
    SaveUlong(c, L"WmiExtraMacCount", c->NumMacs);
    Save(c, L"WmiMac", REG_BINARY, c->Mac, sizeof(c->Mac));
    Save(c, L"WmiExtraMacs", REG_BINARY, c->ExtraMacs, sizeof(c->ExtraMacs));
    Save(c, L"WmiServiceBitmap", REG_BINARY, c->ServiceBitmap, sizeof(c->ServiceBitmap));
    if (c->HostChunkCount)
        Save(c, L"WmiHostMemPlan", REG_BINARY, c->HostChunks, c->HostChunkCount * sizeof(*c->HostChunks));
    if (c->HwModeCount)
        Save(c, L"WmiHwModes", REG_BINARY, c->HwModes, c->HwModeCount * sizeof(*c->HwModes));
    if (c->MacPhyCount)
        Save(c, L"WmiMacPhyCaps", REG_BINARY, c->MacPhyCaps, c->MacPhyCount * sizeof(*c->MacPhyCaps));
    if (c->RegCapCount)
        Save(c, L"WmiRegCaps", REG_BINARY, c->RegCaps, c->RegCapCount * sizeof(*c->RegCaps));
    SaveUlong(c, L"WmiCaptureCount", c->FramesSaved);
    if (c->FramesSaved)
        Save(c, L"WmiFrames", REG_BINARY, c->Frames, c->FramesSaved * sizeof(*c->Frames));
    ReportCe(c, phase, status);
    ExFreePoolWithTag(c, 'ecPN');
    return NT_SUCCESS(status) ? scanStatus : status;
}
