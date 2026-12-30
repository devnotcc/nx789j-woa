#include <ntifs.h>
#include "nxpeach.h"

enum {
    MhiConfig = 0x10, MhiChannelDbOffset = 0x18, MhiEventDbOffset = 0x20, MhiMisc = 0x24,
    MhiBhieOffset = 0x2c, MhiControl = 0x38, MhiStatus = 0x48,
    MhiChannelContexts = 0x58, MhiEventContexts = 0x60, MhiCommandContext = 0x68,
    MhiCommandDb = 0x70, MhiControlBase = 0x80, MhiControlLimit = 0x88,
    MhiDataBase = 0x98, MhiDataLimit = 0xa0, MhiExecEnv = 0x128,
    BhieBase = 0x224, BhieTxAddress = 0x250, BhieTxSize = 0x258,
    BhieTxDoorbell = 0x260, BhieTxStatus = 0x268,
    BhieRxAddress = 0x284, BhieRxSize = 0x28c, BhieRxDoorbell = 0x294, BhieRxStatus = 0x29c,
    ChannelDb = 0x300, EventDb = 0x700, WakeDb = ChannelDb + 127 * 8,
    MhiReset = 2, MhiReady = 1, MhiSystemError = 4,
    StateMask = 0xff00, StateM0 = 0x200, StateM1 = 0x300, StateM2 = 0x400,
    EePbl = 0, EeSbl = 1, EeAmss = 2, EeRddm = 3,
    ChannelCount = 128, DefaultEvents = 2, StockEvents = 4, StockPostedEvents = 3, IpcrTx = 20, IpcrRx = 21,
    ControlEvents = 32, DataEvents = 256, CommandEntries = 128, TransferEntries = 64,
    EventContextOffset = 0x2000, CommandContextOffset = 0x3000,
    ControlRingOffset = 0x4000, DataRingOffset = 0x5000, CommandRingOffset = 0x6000,
    TxRingOffset = 0x7000, RxRingOffset = 0x8000, ControlBytes = 0x9000,
    ThirdRingOffset = ControlBytes, FourthRingOffset = ThirdRingOffset + PAGE_SIZE,
    StockControlBytes = FourthRingOffset + PAGE_SIZE,
    RxCount = 8, RxBytes = PEACH_IPCR_BYTES, PacketLimit = 4, SampleLimit = 64,
    InboxCount = 16,
    SegmentBytes = PEACH_SBL_BYTES,
    SegmentCount = (PEACH_FW_BYTES - PEACH_SBL_BYTES + SegmentBytes - 1) / SegmentBytes,
    RddmBytes = 0x780000, RddmSegments = RddmBytes / SegmentBytes,
    DumpHeaderPrefix = 8, DumpEntrySize = 64, DumpMaxEntries = 32,
    StartCommand = 0x12, CommandCompletion = 0x21, TransferEvent = 0x22,
    StateEvent = 0x20, EeEvent = 0x40, SuccessCode = 1, EndTransferCode = 2,
    OverflowCode = 3, EndBlockCode = 4, ChannelEnabled = 1, BurstDisabled = 2 << 8,
    TransferEot = (2 << 16) | (1 << 9), SequenceMask = 0x3fffffff,
    StageReady = 1, StageSbl, StageM0, StageBhie, StageMission, StageTx, StageRx, StagePackets,
    StageObserve, StageWlfw, StartTraceLimit = 8, EventSweepLimit = 4,
    StartSubmitted = 1, StartDeadline, StartRering, StartFinished
};

typedef struct {
    ULONG Low, High;
} MHI_ADDRESS;

typedef struct {
    ULONG Config, Type, Index;
    MHI_ADDRESS Base, Length;
    volatile MHI_ADDRESS Read;
    MHI_ADDRESS Write;
} MHI_RING_CONTEXT;

typedef struct {
    ULONGLONG Pointer;
    ULONG LengthOrCode, TypeAndChannel;
} MHI_TRE;

typedef struct {
    ULONGLONG Address, Size;
} MHI_VECTOR;

typedef struct {
    MHI_RING_CONTEXT *Context;
    MHI_TRE *Elements;
    ULONG Address, Count, Consumer, Doorbell;
} PEACH_EVENT_RING;

typedef struct {
    ULONG Stage, ElapsedMs, Control, Status, ExecEnv, BhieStatus, IsrCount;
} MHI_SAMPLE;

typedef struct {
    ULONG Channel, Step, ElapsedMs, Status, Isr, Ack, Dpc, NoLatch, Coalesced;
    ULONG CmdReadLow, CmdReadHigh, CmdWrite, CmdCode, CompletionRing, MhiStatus, EeEvent;
    struct {
        ULONG ReadLow, ReadHigh, Consumer, Write, NextType, NextCode;
    } Ring[StockPostedEvents];
} MHI_START_SAMPLE;

typedef struct {
    ULONG Size;
    UCHAR Data[RxBytes];
} PEACH_IPCR_PACKET;

struct _PEACH_MHI_CONTEXT {
    PEACH_DMA Segments[SegmentCount], Vectors, Control, Rx, Tx;
    PEACH_DMA Dump[RddmSegments], DumpVectors;
    PEACH_EVENT_RING Events[StockPostedEvents];
    PEACH_IPCR_PACKET *Inbox;
    WDFKEY Key;
    BOOLEAN Exposed, BhiePublished, Wake, CommandPending;
    BOOLEAN RddmPublished, RddmArmed, UseStockEvents, SkipIpcr, ReadMisc;
    BOOLEAN TxPending, TxDoorbellPending, RxDoorbellPending, SecondBoot;
    BOOLEAN RingsLive; // owner 0.18.0.3: Events[] built for the current boot (Exposed stays set for cleanup)
    ULONG ImageSum, VectorSum; // owner 0.18.0.4: staged BHIe image / vector table checksums (kept by Reinitialize)
    HANDLE Firmware; // owner 0.18.0.6: kept open to restage the BHIe image for the second boot
    ULONG InboxHead, InboxUsed, RxConsumer, RxProducer, TxProducer, TxPendingIndex, TxCompletion;
    ULONG Sequence, CommandIndex, CommandCode, SeenRx, Packets, SampleCount;
    ULONG RddmSequence, RddmStatus, RddmEe, RddmWritten;
    ULONG ControlRegister, StatusRegister, ExecEnv, BhieStatus;
    ULONG StateEventCode, EeEventCode, EventsSeen;
    ULONG CommandRingSeen, StartSamples;
    ULONGLONG Start;
    MHI_SAMPLE Samples[SampleLimit];
    MHI_START_SAMPLE StartTrace[StartTraceLimit];
};

C_ASSERT(sizeof(MHI_RING_CONTEXT) == 44);
C_ASSERT(FIELD_OFFSET(MHI_RING_CONTEXT, Read) == 28);
C_ASSERT(sizeof(MHI_TRE) == 16);
C_ASSERT(sizeof(MHI_START_SAMPLE) == 136);
C_ASSERT(sizeof(MHI_VECTOR) == 16);
C_ASSERT(SegmentCount * sizeof(MHI_VECTOR) == 0xd0);
C_ASSERT(RddmSegments * sizeof(MHI_VECTOR) == 0xf0);
C_ASSERT(ChannelCount * sizeof(MHI_RING_CONTEXT) <= EventContextOffset);

static ULONGLONG
Now100ns(VOID)
{
    ULONG64 qpc;
    return KeQueryInterruptTimePrecise(&qpc);
}

static ULONG
ReadMmio(PEACH_DEVICE *p, ULONG Offset)
{
    return READ_REGISTER_ULONG((PULONG)(p->Bar + Offset));
}

static VOID
WriteMmio(PEACH_DEVICE *p, ULONG Offset, ULONG Value)
{
    WRITE_REGISTER_ULONG((PULONG)(p->Bar + Offset), Value);
}

static VOID
WriteAddress(PEACH_DEVICE *p, ULONG Offset, ULONG Low)
{
    WriteMmio(p, Offset + sizeof(ULONG), 0);
    WriteMmio(p, Offset, Low);
}

BOOLEAN
PeachMhiStopped(PEACH_DEVICE *p)
{
    return InterlockedCompareExchange(&p->Bhi.StopRequested, 0, 0) ||
           InterlockedCompareExchange(&p->Bhi.HardwareGone, 0, 0) || p->Bhi.RestartMmioUnsafe;
}

static VOID
SaveValue(PEACH_MHI_CONTEXT *m, PCWSTR Label, ULONG Type, PVOID Data, ULONG Size)
{
    UNICODE_STRING name;

    if (!m->Key)
        return;
    RtlInitUnicodeString(&name, Label);
    (void)WdfRegistryAssignValue(m->Key, &name, Type, Size, Data);
}

static VOID
SaveDword(PEACH_MHI_CONTEXT *m, PCWSTR Label, ULONG Value)
{
    SaveValue(m, Label, REG_DWORD, &Value, sizeof(Value));
}

static BOOLEAN
ReadFlag(WDFKEY Key, PCWSTR Label)
{
    UNICODE_STRING name;
    ULONG value;

    RtlInitUnicodeString(&name, Label);
    return NT_SUCCESS(WdfRegistryQueryULong(Key, &name, &value)) && value == 1;
}

static VOID
ReportRddm(PEACH_MHI_CONTEXT *m, PCWSTR Phase, NTSTATUS Status)
{
    UNICODE_STRING phase;

    RtlInitUnicodeString(&phase, Phase);
    SaveDword(m, L"MhiRddmNtStatus", (ULONG)Status);
    SaveDword(m, L"MhiRddmSequence", m->RddmSequence);
    SaveDword(m, L"MhiRddmRxStatus", m->RddmStatus);
    SaveDword(m, L"MhiRddmEe", m->RddmEe);
    SaveDword(m, L"MhiRddmBytesWritten", m->RddmWritten);
    SaveValue(m, L"MhiRddmPhase", REG_SZ, phase.Buffer, phase.Length + sizeof(WCHAR));
}

static VOID
Report(PEACH_MHI_CONTEXT *m, PCWSTR Phase, NTSTATUS Status)
{
    UNICODE_STRING phase;

    if (!m->Key)
        return;
    RtlInitUnicodeString(&phase, Phase);
    SaveDword(m, L"MhiNtStatus", (ULONG)Status);
    SaveDword(m, L"MhiSequence", m->Sequence);
    SaveDword(m, L"MhiEventCount", m->EventsSeen);
    SaveDword(m, L"MhiLastStateEvent", m->StateEventCode);
    SaveDword(m, L"MhiLastEeEvent", m->EeEventCode);
    SaveDword(m, L"MhiLastCommandCode", m->CommandCode);
    SaveDword(m, L"MhiStartSampleCount", m->StartSamples);
    if (m->StartSamples)
        SaveValue(m, L"MhiStartSamples", REG_BINARY, m->StartTrace, m->StartSamples * sizeof(MHI_START_SAMPLE));
    SaveDword(m, L"MhiPacketCount", m->Packets);
    SaveDword(m, L"MhiSampleCount", m->SampleCount);
    if (m->SampleCount)
        SaveValue(m, L"MhiSamples", REG_BINARY, m->Samples, m->SampleCount * sizeof(MHI_SAMPLE));
    SaveValue(m, L"MhiPhase", REG_SZ, phase.Buffer, phase.Length + sizeof(WCHAR));
    if (m->SecondBoot) {
        SaveValue(m, L"MhiSecondPhase", REG_SZ, phase.Buffer, phase.Length + sizeof(WCHAR));
        SaveDword(m, L"MhiSecondStatus", (ULONG)Status);
    }
}

NTSTATUS
PeachAllocateDma(PEACH_DEVICE *p, PEACH_DMA *dma, ULONG Size)
{
    // Keep the 0.7.3.0 ceiling for transport, firmware images and dump buffers.
    return PeachAllocateDmaCapped(p, dma, Size, 0xffffffffUL); // owner 0.8.0.1: transport back to full 32-bit (ch20 START timed out with the cap)
}

NTSTATUS
PeachAllocateDmaCapped(PEACH_DEVICE *p, PEACH_DMA *dma, ULONG Size, ULONG Maximum)
{
    PHYSICAL_ADDRESS maximum;
    PDMA_ADAPTER adapter = p->Bhi.Adapter;

    maximum.QuadPart = Maximum;
    dma->Size = Size;
    dma->Va = adapter->DmaOperations->AllocateCommonBufferEx(adapter, &maximum, Size, &dma->Logical,
                                                             FALSE, MM_ANY_NODE_OK);
    if (!dma->Va)
        return STATUS_INSUFFICIENT_RESOURCES;
    if (dma->Logical.QuadPart < PAGE_SIZE || dma->Logical.QuadPart > maximum.QuadPart + 1 - Size ||
        (dma->Logical.LowPart & (PAGE_SIZE - 1))) {
        PeachFreeDma(p, dma);
        return STATUS_INVALID_ADDRESS;
    }
    RtlZeroMemory(dma->Va, Size);
    return STATUS_SUCCESS;
}

VOID
PeachFreeDma(PEACH_DEVICE *p, PEACH_DMA *dma)
{
    PDMA_ADAPTER adapter = p->Bhi.Adapter;

    if (dma->Va)
        adapter->DmaOperations->FreeCommonBuffer(adapter, dma->Size, dma->Logical, dma->Va, FALSE);
    RtlZeroMemory(dma, sizeof(*dma));
}

static VOID ImageSums(PEACH_MHI_CONTEXT *m, ULONG *Image, ULONG *Vector); // owner 0.18.0.4

NTSTATUS
PeachMhiPrepare(WDFDEVICE Device, HANDLE Firmware)
{
    PEACH_DEVICE *p = PeachGet(Device);
    PEACH_MHI_CONTEXT *m;
    MHI_VECTOR *vectors;
    LARGE_INTEGER offset;
    LARGE_INTEGER reportTime;
    IO_STATUS_BLOCK iosb;
    ULONG i, size;
    NTSTATUS status;

    m = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*m), 'ihMN');
    if (!m)
        return PeachBhiLog(Device, L"mhi-context-allocation-failed", STATUS_INSUFFICIENT_RESOURCES);
    p->Mhi = m;
    status = WdfDriverOpenParametersRegistryKey(WdfDeviceGetDriver(Device), KEY_SET_VALUE | KEY_QUERY_VALUE,
                                                WDF_NO_OBJECT_ATTRIBUTES, &m->Key);
    if (!NT_SUCCESS(status))
        return PeachBhiLog(Device, L"mhi-log-key-failed", status);
    m->UseStockEvents = ReadFlag(m->Key, L"MhiStockEvents");
    m->SkipIpcr = p->Mode == PeachMhi && ReadFlag(m->Key, L"MhiSkipIpcr");
    m->ReadMisc = ReadFlag(m->Key, L"MhiReadMisc");
    SaveDword(m, L"MhiReportSchema", 6);
    SaveDword(m, L"MhiStartSampleCount", 0);
    SaveDword(m, L"MhiEffectiveEventCount", m->UseStockEvents ? StockEvents : DefaultEvents);
    SaveDword(m, L"MhiEffectiveSkipIpcr", m->SkipIpcr);
    SaveDword(m, L"MhiMiscRead", FALSE);
    SaveDword(m, L"MhiBhiAtEndValid", FALSE);
    SaveDword(m, L"MhiRddmCapacity", RddmBytes);
    SaveDword(m, L"MhiRddmHeaderBytes", 0);
    SaveDword(m, L"MhiRddmHeaderVersion", 0);
    {
        ULONGLONG zero = 0;
        SaveValue(m, L"MhiRddmDeclaredBytes", REG_QWORD, &zero, sizeof(zero));
    }
    SaveDword(m, L"MhiRddmHeaderValid", 0);
    SaveDword(m, L"MhiRddmCaptureBytes", 0);
    ReportRddm(m, L"rddm-allocate", STATUS_SUCCESS);
    SaveDword(m, L"MhiDmaPinned", FALSE);
    KeQuerySystemTimePrecise(&reportTime);
    SaveValue(m, L"MhiReportTime", REG_QWORD, &reportTime, sizeof(reportTime));
    Report(m, L"mhi-stage-image", STATUS_SUCCESS);

    status = PeachAllocateDma(p, &m->Vectors, SegmentCount * sizeof(MHI_VECTOR));
    if (NT_SUCCESS(status))
        status = PeachAllocateDma(p, &m->Control, m->UseStockEvents ? StockControlBytes : ControlBytes);
    if (NT_SUCCESS(status))
        status = PeachAllocateDma(p, &m->Rx, RxCount * RxBytes);
    if (NT_SUCCESS(status) && p->Mode >= PeachWlfw) {
        status = PeachAllocateDma(p, &m->Tx, RxBytes);
        if (NT_SUCCESS(status)) {
            m->Inbox = ExAllocatePool2(POOL_FLAG_NON_PAGED, InboxCount * sizeof(*m->Inbox), 'niPN');
            if (!m->Inbox)
                status = STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    vectors = m->Vectors.Va;
    offset.QuadPart = PEACH_SBL_BYTES;
    for (i = 0; NT_SUCCESS(status) && i < SegmentCount; ++i) {
        if (PeachMhiStopped(p)) {
            status = STATUS_CANCELLED;
            break;
        }
        size = min((ULONG)(PEACH_FW_BYTES - offset.QuadPart), (ULONG)SegmentBytes);
        status = PeachAllocateDma(p, &m->Segments[i], size);
        if (!NT_SUCCESS(status))
            break;
        status = ZwReadFile(Firmware, NULL, NULL, NULL, &iosb, m->Segments[i].Va, size, &offset, NULL);
        if (NT_SUCCESS(status) && iosb.Information != size)
            status = STATUS_END_OF_FILE;
        vectors[i].Address = m->Segments[i].Logical.QuadPart;
        vectors[i].Size = size;
        offset.QuadPart += size;
    }
    if (NT_SUCCESS(status)) {
        status = PeachAllocateDma(p, &m->DumpVectors, RddmSegments * sizeof(MHI_VECTOR));
        vectors = m->DumpVectors.Va;
        for (i = 0; NT_SUCCESS(status) && i < RddmSegments; ++i) {
            status = PeachMhiStopped(p) ? STATUS_CANCELLED : PeachAllocateDma(p, &m->Dump[i], SegmentBytes);
            if (NT_SUCCESS(status)) {
                vectors[i].Address = m->Dump[i].Logical.QuadPart;
                vectors[i].Size = SegmentBytes;
            }
        }
        ReportRddm(m, NT_SUCCESS(status) ? L"rddm-ready-to-arm" : L"rddm-allocation-failed", status);
    }
    if (NT_SUCCESS(status)) {
        ImageSums(m, &m->ImageSum, &m->VectorSum); // owner 0.18.0.4
        if (p->Mode >= PeachWmi) // owner 0.18.0.6: the first boot writes into the image segments
            SaveDword(m, L"MhiFirmwareDupStatus", (ULONG)ZwDuplicateObject(NtCurrentProcess(), Firmware,
                      NtCurrentProcess(), &m->Firmware, 0, OBJ_KERNEL_HANDLE, DUPLICATE_SAME_ACCESS));
    }
    Report(m, NT_SUCCESS(status) ? L"mhi-image-staged" : L"mhi-stage-image-failed", status);
    return status;
}

static NTSTATUS
Sample(PEACH_DEVICE *p, ULONG Stage, BOOLEAN Boundary)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    MHI_SAMPLE *s;
    ULONG now;
    NTSTATUS status;

    if (PeachMhiStopped(p))
        return STATUS_CANCELLED;
    m->ControlRegister = ReadMmio(p, MhiControl);
    m->StatusRegister = ReadMmio(p, MhiStatus);
    m->ExecEnv = ReadMmio(p, MhiExecEnv);
    m->BhieStatus = ReadMmio(p, BhieTxStatus);
    status = STATUS_SUCCESS;
    if (m->ControlRegister == MAXULONG || m->StatusRegister == MAXULONG ||
        m->ExecEnv == MAXULONG || m->BhieStatus == MAXULONG)
        status = STATUS_DEVICE_NOT_CONNECTED;
    else if (m->ExecEnv == EeRddm || (m->StatusRegister & MhiSystemError) || m->StateEventCode == 0xff)
        status = STATUS_DEVICE_PROTOCOL_ERROR;

    now = (ULONG)((Now100ns() - m->Start) / 10000);
    if (m->SampleCount) {
        s = &m->Samples[m->SampleCount - 1];
        if (!Boundary && NT_SUCCESS(status) && s->Stage == Stage && s->Control == m->ControlRegister &&
            s->Status == m->StatusRegister && s->ExecEnv == m->ExecEnv && s->BhieStatus == m->BhieStatus &&
            now - s->ElapsedMs < 250)
            return status;
    }
    if (m->SampleCount < SampleLimit)
        ++m->SampleCount;
    s = &m->Samples[m->SampleCount - 1];
    s->Stage = Stage;
    s->ElapsedMs = now;
    s->Control = m->ControlRegister;
    s->Status = m->StatusRegister;
    s->ExecEnv = m->ExecEnv;
    s->BhieStatus = m->BhieStatus;
    s->IsrCount = (ULONG)InterlockedCompareExchange(&p->IsrCount, 0, 0);
    return status;
}

static VOID
InitRing(MHI_RING_CONTEXT *Context, ULONG Address, ULONG Count)
{
    // All buffers have 32-bit device addresses. Reserved fields start at zero.
    Context->Base.Low = Address;
    Context->Length.Low = Count * sizeof(MHI_TRE);
    Context->Read.Low = Address;
    Context->Write.Low = Address;
}

static NTSTATUS
StartController(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    PUCHAR buffer = m->Control.Va;
    ULONG base = m->Control.Logical.LowPart;
    MHI_RING_CONTEXT *channels = (MHI_RING_CONTEXT *)buffer;
    MHI_RING_CONTEXT *events = (MHI_RING_CONTEXT *)(buffer + EventContextOffset);
    MHI_RING_CONTEXT *command = (MHI_RING_CONTEXT *)(buffer + CommandContextOffset);
    ULONG config, ctrl, i, low, high;
    const ULONG offsets[StockPostedEvents] = { ControlRingOffset, DataRingOffset, ThirdRingOffset };
    const ULONG counts[StockPostedEvents] = { ControlEvents, DataEvents, ControlEvents };
    ULONG posted = m->UseStockEvents ? StockPostedEvents : DefaultEvents;
    ULONG advertised = m->UseStockEvents ? StockEvents : DefaultEvents;

    if (PeachMhiStopped(p))
        return STATUS_CANCELLED;
    config = ReadMmio(p, MhiConfig);
    if (config == MAXULONG || (config & 0xff) != ChannelCount ||
        ReadMmio(p, MhiChannelDbOffset) != ChannelDb || ReadMmio(p, MhiEventDbOffset) != EventDb)
        return STATUS_DEVICE_CONFIGURATION_ERROR;

    channels[IpcrTx].Config = BurstDisabled;
    channels[IpcrTx].Type = 1;
    channels[IpcrTx].Index = 1;
    channels[IpcrRx].Config = BurstDisabled;
    channels[IpcrRx].Type = 2;
    channels[IpcrRx].Index = 1;
    InitRing(&channels[IpcrTx], base + TxRingOffset, TransferEntries);
    InitRing(&channels[IpcrRx], base + RxRingOffset, TransferEntries);
    InitRing(command, base + CommandRingOffset, CommandEntries);
    for (i = 0; i < posted; ++i) {
        PEACH_EVENT_RING *ring = &m->Events[i];
        ring->Context = &events[i];
        ring->Elements = (MHI_TRE *)(buffer + offsets[i]);
        ring->Address = base + offsets[i];
        ring->Count = counts[i];
        ring->Doorbell = EventDb + i * 8;
        InitRing(ring->Context, ring->Address, ring->Count);
        ring->Context->Config = 0; // INTMODC/INTMODT disabled.
        ring->Context->Type = 1;
        ring->Context->Index = 0; // Every posted ring shares the sole MSI.
        ring->Context->Write.Low += (ring->Count - 1) * sizeof(MHI_TRE);
    }
    if (m->UseStockEvents) {
        // Stock advertises four rings but only posts three in the boot trace.
        InitRing(&events[3], base + FourthRingOffset, ControlEvents);
        events[3].Type = 1;
    }

    ctrl = ReadMmio(p, MhiControl);
    if (ctrl == MAXULONG || (ctrl & MhiReset))
        return STATUS_DEVICE_NOT_READY;

    // Cover the buffers handed to this controller with the same control and data aperture.
    low = min(base, m->Rx.Logical.LowPart);
    high = max(base + m->Control.Size - 1, m->Rx.Logical.LowPart + m->Rx.Size - 1);
    if (m->Tx.Va) {
        low = min(low, m->Tx.Logical.LowPart);
        high = max(high, m->Tx.Logical.LowPart + m->Tx.Size - 1);
    }
    low = min(low, m->Vectors.Logical.LowPart);
    high = max(high, m->Vectors.Logical.LowPart + m->Vectors.Size - 1);
    for (i = 0; i < SegmentCount; ++i) {
        low = min(low, m->Segments[i].Logical.LowPart);
        high = max(high, m->Segments[i].Logical.LowPart + m->Segments[i].Size - 1);
    }
    if (m->RddmArmed) {
        low = min(low, m->DumpVectors.Logical.LowPart);
        high = max(high, m->DumpVectors.Logical.LowPart + m->DumpVectors.Size - 1);
        for (i = 0; i < RddmSegments; ++i) {
            low = min(low, m->Dump[i].Logical.LowPart);
            high = max(high, m->Dump[i].Logical.LowPart + SegmentBytes - 1);
        }
    }

    // From the first context register onward the endpoint may fetch these pages.
    m->Exposed = TRUE;
    m->RingsLive = TRUE; // owner 0.18.0.3
    KeMemoryBarrier();
    WriteAddress(p, MhiChannelContexts, base);
    WriteAddress(p, MhiEventContexts, base + EventContextOffset);
    WriteAddress(p, MhiCommandContext, base + CommandContextOffset);
    // Owner: full 32-bit DMA window like Linux ath11k/ath12k (iova_start 0, iova_stop = DMA mask). The tight window
    // above excluded the later QMI host-memory segments and the firmware asserted right after the memory response.
    UNREFERENCED_PARAMETER(low);
    UNREFERENCED_PARAMETER(high);
    WriteAddress(p, MhiControlBase, 0);
    WriteAddress(p, MhiControlLimit, 0xffffffffUL);
    WriteAddress(p, MhiDataBase, 0);
    WriteAddress(p, MhiDataLimit, 0xffffffffUL);
    WriteMmio(p, MhiConfig, (config & 0xffff) | (advertised << 16));
    if (ReadMmio(p, MhiChannelContexts) != base ||
        ReadMmio(p, MhiEventContexts) != base + EventContextOffset ||
        ReadMmio(p, MhiCommandContext) != base + CommandContextOffset)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    if (m->ReadMisc && !PeachMhiStopped(p)) {
        ULONG misc[5], j;

        misc[0] = ReadMmio(p, MhiMisc);
        for (j = 1; j < RTL_NUMBER_OF(misc); ++j)
            misc[j] = ReadMmio(p, 0xa30 + (j - 1) * sizeof(ULONG));
        SaveValue(m, L"MhiMiscBeforeM0", REG_BINARY, misc, sizeof(misc));
        SaveDword(m, L"MhiMiscRead", TRUE);
    }
    for (i = 0; i < posted; ++i)
        WriteAddress(p, m->Events[i].Doorbell, m->Events[i].Context->Write.Low);
    WriteMmio(p, MhiControl, (ctrl & ~StateMask) | StateM0);
    return STATUS_SUCCESS;
}

static VOID
SetRxTre(PEACH_MHI_CONTEXT *m, ULONG Index)
{
    MHI_TRE *rx = (MHI_TRE *)((PUCHAR)m->Control.Va + RxRingOffset);

    rx[Index].Pointer = (ULONGLONG)m->Rx.Logical.LowPart + (Index % RxCount) * RxBytes;
    rx[Index].LengthOrCode = RxBytes;
    rx[Index].TypeAndChannel = TransferEot;
}

static VOID
PublishRx(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    MHI_RING_CONTEXT *channels = m->Control.Va;

    channels[IpcrRx].Write.Low = m->Control.Logical.LowPart + RxRingOffset + m->RxProducer * sizeof(MHI_TRE);
    KeMemoryBarrier();
    WriteAddress(p, ChannelDb + IpcrRx * 8, channels[IpcrRx].Write.Low);
    m->RxDoorbellPending = FALSE;
}

static NTSTATUS
HandleEvent(PEACH_MHI_CONTEXT *m, const MHI_TRE *tre, ULONG RingIndex)
{
    static const PCWSTR names[PacketLimit] = {
        L"MhiPacket0", L"MhiPacket1", L"MhiPacket2", L"MhiPacket3"
    };
    static const PCWSTR codeNames[PacketLimit] = {
        L"MhiPacket0Code", L"MhiPacket1Code", L"MhiPacket2Code", L"MhiPacket3Code"
    };
    ULONG type = (tre->TypeAndChannel >> 16) & 0xff;
    ULONG code = tre->LengthOrCode >> 24;
    ULONG base = m->Control.Logical.LowPart;
    ULONG slot, size, channel;

    ++m->EventsSeen;
    switch (type) {
    case StateEvent:
        m->StateEventCode = code;
        break;
    case EeEvent:
        m->EeEventCode = code;
        break;
    case CommandCompletion:
        m->CommandRingSeen = RingIndex;
        if (!m->CommandPending ||
            tre->Pointer != (ULONGLONG)base + CommandRingOffset + m->CommandIndex * sizeof(MHI_TRE))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        m->CommandCode = code;
        m->CommandPending = FALSE;
        if (code != SuccessCode)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        break;
    case TransferEvent:
        channel = tre->TypeAndChannel >> 24;
        if (code == 5 || code == 6) {
            if (channel == IpcrRx && m->Inbox)
                m->RxDoorbellPending = TRUE;
            if (channel == IpcrTx && m->TxPending)
                m->TxDoorbellPending = TRUE;
            break;
        }
        if (channel == IpcrTx && m->Inbox) {
            if (!m->TxPending ||
                tre->Pointer != (ULONGLONG)base + TxRingOffset + m->TxPendingIndex * sizeof(MHI_TRE))
                return STATUS_DEVICE_PROTOCOL_ERROR;
            m->TxCompletion = code;
            m->TxPending = FALSE;
            m->TxDoorbellPending = FALSE;
            if (code != EndTransferCode && code != EndBlockCode)
                return STATUS_IO_DEVICE_ERROR;
            break;
        }
        if (channel != IpcrRx)
            break;
        size = tre->LengthOrCode & 0xffff;
        if (m->Inbox) {
            PEACH_IPCR_PACKET *packet;
            if (tre->Pointer != (ULONGLONG)base + RxRingOffset + m->RxConsumer * sizeof(MHI_TRE) ||
                size > RxBytes || (code != EndTransferCode && code != EndBlockCode))
                return STATUS_DEVICE_PROTOCOL_ERROR;
            if (m->InboxUsed == InboxCount)
                return STATUS_BUFFER_OVERFLOW;
            slot = m->RxConsumer % RxCount;
            packet = &m->Inbox[(m->InboxHead + m->InboxUsed) % InboxCount];
            packet->Size = size;
            RtlCopyMemory(packet->Data, (PUCHAR)m->Rx.Va + slot * RxBytes, size);
            ++m->InboxUsed;
            m->RxConsumer = (m->RxConsumer + 1) % TransferEntries;
            SetRxTre(m, m->RxProducer);
            m->RxProducer = (m->RxProducer + 1) % TransferEntries;
            m->RxDoorbellPending = TRUE;
            break;
        }
        if (tre->Pointer < (ULONGLONG)base + RxRingOffset ||
            tre->Pointer >= (ULONGLONG)base + RxRingOffset + RxCount * sizeof(MHI_TRE) ||
            (tre->Pointer & (sizeof(MHI_TRE) - 1)) ||
            (code != EndTransferCode && code != EndBlockCode && code != OverflowCode))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        slot = (ULONG)(tre->Pointer - base - RxRingOffset) / sizeof(MHI_TRE);
        if (size > RxBytes || (m->SeenRx & (1UL << slot)))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        m->SeenRx |= 1UL << slot;
        if (size && m->Packets < PacketLimit) {
            SaveValue(m, names[m->Packets], REG_BINARY, (PUCHAR)m->Rx.Va + slot * RxBytes, size);
            SaveDword(m, codeNames[m->Packets], code);
            ++m->Packets;
        }
        break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
SweepEvents(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    ULONG i;

    for (i = 0; i < (m->UseStockEvents ? StockPostedEvents : DefaultEvents); ++i) {
        PEACH_EVENT_RING *ring = &m->Events[i];
        ULONG next = ring->Context->Read.Low;
        ULONG producer, first = ring->Consumer;

        KeMemoryBarrier(); // device publishes its producer pointer after writing the TREs
        if (ring->Context->Read.High || next < ring->Address ||
            next - ring->Address >= ring->Count * sizeof(MHI_TRE) ||
            (next & (sizeof(MHI_TRE) - 1)))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        producer = (next - ring->Address) / sizeof(MHI_TRE);
        while (ring->Consumer != producer) {
            MHI_TRE tre = ring->Elements[ring->Consumer];
            NTSTATUS status = HandleEvent(m, &tre, i);
            if (!NT_SUCCESS(status))
                return status;
            ring->Consumer = (ring->Consumer + 1) % ring->Count;
        }
        if (first != producer) {
            ULONG last = (producer + ring->Count - 1) % ring->Count;
            ring->Context->Write.Low = ring->Address + last * sizeof(MHI_TRE);
            KeMemoryBarrier();
            if (PeachMhiStopped(p))
                return STATUS_CANCELLED;
            WriteAddress(p, ring->Doorbell, ring->Context->Write.Low);
        }
    }
    return m->StateEventCode == 0xff ? STATUS_DEVICE_PROTOCOL_ERROR : STATUS_SUCCESS;
}

static NTSTATUS
DrainEvents(PEACH_DEVICE *p)
{
    ULONG pass;

    // The worker is the sole consumer. Sweep again if a device update could
    // have landed on an earlier ring while another ring was being drained.
    for (pass = 0; pass < EventSweepLimit; ++pass) {
        LONG irq = InterlockedCompareExchange(&p->IsrCount, 0, 0);
        ULONG events = p->Mhi->EventsSeen;
        NTSTATUS status = SweepEvents(p);

        if (!NT_SUCCESS(status))
            return status;
        if (events == p->Mhi->EventsSeen && irq == InterlockedCompareExchange(&p->IsrCount, 0, 0))
            break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
WaitForStage(PEACH_DEVICE *p, ULONG Stage, ULONG TimeoutMs)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    ULONGLONG limit = Now100ns() + (ULONGLONG)TimeoutMs * 10000;
    LARGE_INTEGER delay;
    NTSTATUS status;
    BOOLEAN met = FALSE, first = TRUE;

    delay.QuadPart = Stage == StageTx || Stage == StageRx ? -10000 : -100000;
    for (;;) {
        LONG irq = InterlockedCompareExchange(&p->IsrCount, 0, 0);

        status = Sample(p, Stage, first);
        if (!NT_SUCCESS(status))
            return status;
        first = FALSE;
        if (m->RingsLive) { // owner 0.18.0.3: was Exposed; Events[] are zeroed by PeachMhiReinitialize
            status = DrainEvents(p);
            if (!NT_SUCCESS(status))
                return status;
        }
        if (!m->Wake && m->RingsLive && ((m->StatusRegister & StateMask) == StateM0 ||
                                     (m->StatusRegister & StateMask) == StateM2)) {
            WriteAddress(p, WakeDb, 1);
            m->Wake = TRUE;
        }
        if (m->RingsLive && (m->StatusRegister & StateMask) == StateM1)
            WriteMmio(p, MhiControl, (m->ControlRegister & ~StateMask) | StateM0);

        switch (Stage) {
        case StageReady:
            met = !(m->ControlRegister & MhiReset) && (m->StatusRegister & MhiReady);
            break;
        case StageSbl:
            if (m->ExecEnv != EePbl && m->ExecEnv != EeSbl)
                return STATUS_DEVICE_PROTOCOL_ERROR;
            met = m->ExecEnv == EeSbl;
            break;
        case StageM0:
            met = (m->StatusRegister & StateMask) == StateM0;
            break;
        case StageBhie:
            if ((m->BhieStatus & SequenceMask) == m->Sequence) {
                if ((m->BhieStatus >> 30) == 3)
                    return STATUS_DEVICE_PROTOCOL_ERROR;
                met = (m->BhieStatus >> 30) == 2;
            }
            break;
        case StageMission:
            met = m->ExecEnv == EeAmss && (m->StatusRegister & StateMask) == StateM0;
            break;
        case StageTx:
        case StageRx:
            met = !m->CommandPending;
            break;
        case StagePackets:
            met = m->Packets == PacketLimit || m->SeenRx == (1UL << RxCount) - 1;
            break;
        case StageObserve:
            break;
        }
        if (met)
            return STATUS_SUCCESS;
        // Check the deadline only after a final scan of all posted event rings.
        if (Now100ns() >= limit)
            return STATUS_IO_TIMEOUT;
        if (irq == InterlockedCompareExchange(&p->IsrCount, 0, 0))
            (void)KeWaitForSingleObject(&p->Bhi.Event, Executive, KernelMode, FALSE, &delay);
    }
}

// owner 0.18.0.4: rotate-xor checksum of the BHIe image segments and vector table.
static VOID
ImageSums(PEACH_MHI_CONTEXT *m, ULONG *Image, ULONG *Vector)
{
    ULONG i, j, sum = 0;
    for (i = 0; i < SegmentCount; ++i) {
        const ULONG *w = m->Segments[i].Va;
        if (!w)
            continue;
        for (j = 0; j < m->Segments[i].Size / sizeof(ULONG); ++j)
            sum = ((sum << 5) | (sum >> 27)) ^ w[j];
    }
    *Image = sum;
    sum = 0;
    if (m->Vectors.Va)
        for (j = 0; j < m->Vectors.Size / sizeof(ULONG); ++j)
            sum = ((sum << 5) | (sum >> 27)) ^ ((const ULONG *)m->Vectors.Va)[j];
    *Vector = sum;
}

static NTSTATUS
SubmitBhie(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    ULONG doorbell, current;

    if (PeachMhiStopped(p))
        return STATUS_CANCELLED;
    doorbell = ReadMmio(p, BhieTxDoorbell);
    current = ReadMmio(p, BhieTxStatus);
    if (doorbell == MAXULONG || current == MAXULONG)
        return STATUS_DEVICE_NOT_CONNECTED;
    if (m->SecondBoot) { // owner 0.18.0.6: 0.18.0.4 proved the segments differ from the file -> SBL ERRCODE 0x303d
        LARGE_INTEGER offset;
        IO_STATUS_BLOCK iosb;
        ULONG i;
        NTSTATUS rs = m->Firmware ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
        offset.QuadPart = PEACH_SBL_BYTES;
        for (i = 0; NT_SUCCESS(rs) && i < SegmentCount; ++i) {
            if (!m->Segments[i].Va)
                break;
            rs = ZwReadFile(m->Firmware, NULL, NULL, NULL, &iosb, m->Segments[i].Va, m->Segments[i].Size, &offset, NULL);
            if (NT_SUCCESS(rs) && iosb.Information != m->Segments[i].Size)
                rs = STATUS_END_OF_FILE;
            offset.QuadPart += m->Segments[i].Size;
        }
        SaveDword(m, L"MhiRestageStatus", (ULONG)rs);
        KeMemoryBarrier();
    }
    m->Sequence = ((doorbell & SequenceMask) + 1) & SequenceMask;
    while (!m->Sequence || m->Sequence == (current & SequenceMask))
        m->Sequence = (m->Sequence + 1) & SequenceMask;
    { // owner 0.18.0.4
        ULONG image, vector;
        ImageSums(m, &image, &vector);
        SaveDword(m, m->SecondBoot ? L"MhiBhie2Doorbell" : L"MhiBhie1Doorbell", doorbell);
        SaveDword(m, m->SecondBoot ? L"MhiBhie2Status" : L"MhiBhie1Status", current);
        SaveDword(m, m->SecondBoot ? L"MhiBhie2Sequence" : L"MhiBhie1Sequence", m->Sequence);
        SaveDword(m, m->SecondBoot ? L"MhiBhie2ImageSum" : L"MhiBhie1ImageSum", image);
        SaveDword(m, m->SecondBoot ? L"MhiBhie2VectorSum" : L"MhiBhie1VectorSum", vector);
        SaveDword(m, L"MhiStagedImageSum", m->ImageSum);
        SaveDword(m, L"MhiStagedVectorSum", m->VectorSum);
    }
    m->BhiePublished = TRUE;
    KeMemoryBarrier();
    WriteAddress(p, BhieTxAddress, m->Vectors.Logical.LowPart);
    WriteMmio(p, BhieTxSize, m->Vectors.Size);
    if (ReadMmio(p, BhieTxAddress) != m->Vectors.Logical.LowPart ||
        ReadMmio(p, BhieTxAddress + 4) != 0 || ReadMmio(p, BhieTxSize) != m->Vectors.Size)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    WriteMmio(p, BhieTxDoorbell, (doorbell & ~SequenceMask) | m->Sequence);
    return STATUS_SUCCESS;
}

NTSTATUS
PeachMhiArmRddm(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    ULONG doorbell, current;
    NTSTATUS status = STATUS_DEVICE_CONFIGURATION_ERROR;

    if (!m)
        return STATUS_SUCCESS;
    ReportRddm(m, L"rddm-arm", STATUS_SUCCESS);
    if (PeachMhiStopped(p)) {
        status = STATUS_CANCELLED;
        goto failed;
    }
    if (p->Bhi.Before.BhieOffset != BhieBase || ReadMmio(p, MhiBhieOffset) != BhieBase ||
        ReadMmio(p, MhiExecEnv) != EePbl)
        goto failed;
    doorbell = ReadMmio(p, BhieRxDoorbell);
    current = ReadMmio(p, BhieRxStatus);
    m->RddmStatus = current;
    if (doorbell == MAXULONG || current == MAXULONG) {
        status = STATUS_DEVICE_NOT_CONNECTED;
        goto failed;
    }
    m->RddmSequence = ((doorbell & SequenceMask) + 1) & SequenceMask;
    while (!m->RddmSequence || m->RddmSequence == (current & SequenceMask))
        m->RddmSequence = (m->RddmSequence + 1) & SequenceMask;

    m->RddmPublished = TRUE;
    KeMemoryBarrier();
    WriteAddress(p, BhieRxAddress, m->DumpVectors.Logical.LowPart);
    WriteMmio(p, BhieRxSize, m->DumpVectors.Size);
    if (ReadMmio(p, BhieRxAddress) != m->DumpVectors.Logical.LowPart ||
        ReadMmio(p, BhieRxAddress + 4) != 0 || ReadMmio(p, BhieRxSize) != m->DumpVectors.Size) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto failed;
    }
    WriteMmio(p, BhieRxDoorbell, (doorbell & ~SequenceMask) | m->RddmSequence);
    m->RddmArmed = TRUE;
    ReportRddm(m, L"rddm-armed", STATUS_SUCCESS);
    return STATUS_SUCCESS;

failed:
    ReportRddm(m, L"rddm-arm-failed", status);
    return status;
}

static ULONG
DumpLength(PEACH_MHI_CONTEXT *m)
{
    const UCHAR *header = m->Dump[0].Va;
    ULONG version, size, offset;
    ULONGLONG total, entry;
    BOOLEAN hasPayload = FALSE;

    RtlCopyMemory(&version, header, sizeof(version));
    RtlCopyMemory(&size, header + sizeof(ULONG), sizeof(size));
    SaveDword(m, L"MhiRddmHeaderVersion", version);
    SaveDword(m, L"MhiRddmHeaderBytes", size);
    if (size < DumpHeaderPrefix + DumpEntrySize ||
        size > DumpHeaderPrefix + DumpMaxEntries * DumpEntrySize ||
        (size - DumpHeaderPrefix) % DumpEntrySize)
        return RddmBytes;

    total = size;
    for (offset = DumpHeaderPrefix; offset < size; offset += DumpEntrySize) {
        RtlCopyMemory(&entry, header + offset + 2 * sizeof(ULONGLONG), sizeof(entry));
        if (entry > MAXULONGLONG - total)
            return RddmBytes;
        total += entry;
        // A 20-byte filename begins after the three u64 fields and the description.
        hasPayload |= entry && header[offset + 44] >= 0x21 && header[offset + 44] <= 0x7e;
    }
    if (!hasPayload)
        return RddmBytes;
    SaveValue(m, L"MhiRddmDeclaredBytes", REG_QWORD, &total, sizeof(total));
    SaveDword(m, L"MhiRddmHeaderValid", TRUE);
    return (ULONG)min(total, (ULONGLONG)RddmBytes);
}

static NTSTATUS
WriteDump(PEACH_DEVICE *p, ULONG Size)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attr;
    IO_STATUS_BLOCK iosb;
    FILE_ATTRIBUTE_TAG_INFORMATION tag;
    LARGE_INTEGER offset;
    HANDLE directory, file;
    ULONG i, count;
    NTSTATUS status;

    RtlInitUnicodeString(&name, L"\\??\\C:\\peach-stage1");
    InitializeObjectAttributes(&attr, &name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenFile(&directory, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                        &attr, &iosb, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        FILE_DIRECTORY_FILE | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(status))
        return status;
    status = ZwQueryInformationFile(directory, &iosb, &tag, sizeof(tag), FileAttributeTagInformation);
    if (!NT_SUCCESS(status) || (tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        ZwClose(directory);
        return NT_SUCCESS(status) ? STATUS_REPARSE_POINT_ENCOUNTERED : status;
    }
    RtlInitUnicodeString(&name, L"rddm.bin");
    InitializeObjectAttributes(&attr, &name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE |
                                              OBJ_DONT_REPARSE, directory, NULL);
    status = ZwCreateFile(&file, FILE_WRITE_DATA | SYNCHRONIZE, &attr, &iosb, NULL,
                          FILE_ATTRIBUTE_NORMAL, 0, FILE_CREATE,
                          FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    ZwClose(directory);
    if (!NT_SUCCESS(status))
        return status;
    for (i = 0; i < RddmSegments && m->RddmWritten < Size; ++i) {
        if (PeachMhiStopped(p)) {
            status = STATUS_CANCELLED;
            break;
        }
        offset.QuadPart = m->RddmWritten;
        count = min((ULONG)SegmentBytes, Size - m->RddmWritten);
        status = ZwWriteFile(file, NULL, NULL, NULL, &iosb, m->Dump[i].Va, count, &offset, NULL);
        if (!NT_SUCCESS(status))
            break;
        m->RddmWritten += (ULONG)iosb.Information;
        if (iosb.Information != count) {
            status = STATUS_IO_DEVICE_ERROR;
            break;
        }
    }
    if (NT_SUCCESS(status))
        status = ZwFlushBuffersFile(file, &iosb);
    ZwClose(file);
    return status;
}

VOID
PeachMhiCollectRddm(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    LARGE_INTEGER wait;
    ULONGLONG limit;
    ULONG length;
    NTSTATUS status = STATUS_IO_TIMEOUT;
    PCWSTR phase = L"rddm-not-observed";
    BOOLEAN observed = FALSE;

    if (!m || !m->RddmArmed)
        return;
    wait.QuadPart = -100000; // 10 ms fallback for a lost MSI.
    limit = Now100ns() + 10000000ULL; // 1 s to observe a natural EE change.
    do {
        if (PeachMhiStopped(p)) {
            status = STATUS_CANCELLED;
            phase = L"rddm-cancelled";
            break;
        }
        if (ReadMmio(p, MhiBhieOffset) != BhieBase) {
            status = STATUS_DEVICE_NOT_CONNECTED;
            phase = L"rddm-link-lost";
            break;
        }
        m->RddmEe = ReadMmio(p, MhiExecEnv);
        m->RddmStatus = ReadMmio(p, BhieRxStatus);
        if (m->RddmEe == MAXULONG || m->RddmStatus == MAXULONG) {
            status = STATUS_DEVICE_NOT_CONNECTED;
            phase = L"rddm-link-lost";
            break;
        }
        if (m->RddmEe == EeRddm && !observed) {
            observed = TRUE;
            limit = Now100ns() + 150000000ULL; // 15 s once the endpoint enters RDDM.
            phase = L"rddm-rx-timeout";
            ReportRddm(m, L"rddm-wait-rx", STATUS_SUCCESS);
        }
        if (observed && (m->RddmStatus & SequenceMask) == m->RddmSequence) {
            if ((m->RddmStatus >> 30) == 3) {
                phase = L"rddm-rx-error";
                status = STATUS_IO_DEVICE_ERROR;
                break;
            }
            if ((m->RddmStatus >> 30) == 2) {
                KeMemoryBarrier();
                length = DumpLength(m);
                SaveDword(m, L"MhiRddmCaptureBytes", length);
                if (p->Mode >= PeachScan) {
                    // This dump can hold nearby networks' management frames.
                    phase = L"rddm-kept-in-memory";
                    status = STATUS_SUCCESS;
                    break;
                }
                ReportRddm(m, L"rddm-write-file", STATUS_SUCCESS);
                status = WriteDump(p, length);
                phase = NT_SUCCESS(status) ? L"rddm-saved" : L"rddm-file-failed";
                break;
            }
        }
        (void)KeWaitForSingleObject(&p->Bhi.Event, Executive, KernelMode, FALSE, &wait);
    } while (Now100ns() < limit);
    ReportRddm(m, phase, status);
}

static VOID
TraceStart(PEACH_DEVICE *p, MHI_RING_CONTEXT *Command, ULONG Channel, ULONG Step, NTSTATUS Status)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    MHI_START_SAMPLE *s = &m->StartTrace[m->StartSamples++];
    ULONG i;

    s->Channel = Channel;
    s->Step = Step;
    s->ElapsedMs = (ULONG)((Now100ns() - m->Start) / 10000);
    s->Status = (ULONG)Status;
    s->Isr = (ULONG)InterlockedCompareExchange(&p->IsrCount, 0, 0);
    s->Ack = (ULONG)InterlockedCompareExchange(&p->IsrAckCount, 0, 0);
    s->Dpc = (ULONG)InterlockedCompareExchange(&p->DpcCount, 0, 0);
    s->NoLatch = (ULONG)InterlockedCompareExchange(&p->IsrNoLatch, 0, 0);
    s->Coalesced = (ULONG)InterlockedCompareExchange(&p->IsrDpcCoalesced, 0, 0);
    s->CmdReadLow = Command->Read.Low;
    s->CmdReadHigh = Command->Read.High;
    s->CmdWrite = Command->Write.Low;
    s->CmdCode = m->CommandCode;
    s->CompletionRing = m->CommandRingSeen;
    s->MhiStatus = m->StatusRegister;
    s->EeEvent = m->EeEventCode;
    for (i = 0; i < (m->UseStockEvents ? StockPostedEvents : DefaultEvents); ++i) {
        PEACH_EVENT_RING *ring = &m->Events[i];
        volatile MHI_TRE *next = &ring->Elements[ring->Consumer];

        s->Ring[i].ReadLow = ring->Context->Read.Low;
        s->Ring[i].ReadHigh = ring->Context->Read.High;
        s->Ring[i].Consumer = ring->Address + ring->Consumer * sizeof(*next);
        s->Ring[i].Write = ring->Context->Write.Low;
        KeMemoryBarrier();
        s->Ring[i].NextType = next->TypeAndChannel;
        s->Ring[i].NextCode = next->LengthOrCode;
    }
}

static NTSTATUS
StartChannel(PEACH_DEVICE *p, ULONG Channel, ULONG Index)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    PUCHAR buffer = m->Control.Va;
    ULONG base = m->Control.Logical.LowPart;
    MHI_RING_CONTEXT *channels = (MHI_RING_CONTEXT *)buffer;
    MHI_RING_CONTEXT *cmd = (MHI_RING_CONTEXT *)(buffer + CommandContextOffset);
    MHI_TRE *commands = (MHI_TRE *)(buffer + CommandRingOffset);
    ULONG stage = Channel == IpcrTx ? StageTx : StageRx;
    ULONG address = base + CommandRingOffset + Index * sizeof(MHI_TRE);
    NTSTATUS status;

    if (PeachMhiStopped(p))
        return STATUS_CANCELLED;
    channels[Channel].Config = BurstDisabled | ChannelEnabled;
    commands[Index].Pointer = 0;
    commands[Index].LengthOrCode = 0;
    commands[Index].TypeAndChannel = (Channel << 24) | (StartCommand << 16);
    m->CommandPending = TRUE;
    m->CommandCode = 0;
    m->CommandRingSeen = MAXULONG;
    m->CommandIndex = Index;
    cmd->Write.Low = base + CommandRingOffset + ((Index + 1) % CommandEntries) * sizeof(MHI_TRE);
    KeMemoryBarrier();
    WriteAddress(p, MhiCommandDb, cmd->Write.Low);
    (void)ReadMmio(p, MhiStatus); // Flush the posted command doorbell.
    TraceStart(p, cmd, Channel, StartSubmitted, STATUS_PENDING);
    status = WaitForStage(p, stage, 3000);
    if (status == STATUS_IO_TIMEOUT) {
        TraceStart(p, cmd, Channel, StartDeadline, status);
        // Repeat the notification for the same published producer once if the
        // device still reports the old slot. Do not enqueue a second START.
        if (!PeachMhiStopped(p) && m->ExecEnv == EeAmss && (m->StatusRegister & StateMask) == StateM0 &&
            !cmd->Read.High && cmd->Read.Low == address) {
            KeMemoryBarrier();
            WriteAddress(p, MhiCommandDb, cmd->Write.Low);
            (void)ReadMmio(p, MhiStatus);
            TraceStart(p, cmd, Channel, StartRering, STATUS_PENDING);
        }
        status = WaitForStage(p, stage, 1000);
    }
    TraceStart(p, cmd, Channel, StartFinished, status);
    return status;
}

static VOID
PostReceive(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    ULONG i;

    for (i = 0; i < RxCount; ++i)
        SetRxTre(m, i);
    m->RxProducer = RxCount;
    PublishRx(p);
}

static NTSTATUS
PollIpcr(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    NTSTATUS status = Sample(p, StageWlfw, FALSE);

    if (!NT_SUCCESS(status))
        return status;
    if (m->ExecEnv != EeAmss)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    status = DrainEvents(p);
    if (!NT_SUCCESS(status) || PeachMhiStopped(p))
        return NT_SUCCESS(status) ? STATUS_CANCELLED : status;
    if ((m->StatusRegister & StateMask) == StateM0) {
        if (m->RxDoorbellPending)
            PublishRx(p);
        if (m->TxDoorbellPending) {
            MHI_RING_CONTEXT *channels = m->Control.Va;
            WriteAddress(p, ChannelDb + IpcrTx * 8, channels[IpcrTx].Write.Low);
            m->TxDoorbellPending = FALSE;
        }
    } else if ((m->StatusRegister & StateMask) == StateM1) {
        WriteMmio(p, MhiControl, (m->ControlRegister & ~StateMask) | StateM0);
    } else if ((m->StatusRegister & StateMask) == StateM2) {
        WriteAddress(p, WakeDb, 1);
    }
    return STATUS_SUCCESS;
}

static VOID
WaitIpcrEvent(PEACH_DEVICE *p)
{
    LARGE_INTEGER delay;

    delay.QuadPart = -100000;
    (void)KeWaitForSingleObject(&p->Bhi.Event, Executive, KernelMode, FALSE, &delay);
}

NTSTATUS
PeachMhiControlPoll(PEACH_DEVICE *p)
{
    NTSTATUS status = PollIpcr(p);

    if (NT_SUCCESS(status) && (p->Mhi->StatusRegister & StateMask) != StateM0)
        return STATUS_DEVICE_NOT_READY;
    return status;
}

static VOID
ObserveStoppedTx(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    MHI_RING_CONTEXT *channels = m->Control.Va;
    ULONGLONG limit = Now100ns() + 2500000ULL;
    BOOLEAN consumed = FALSE;
    LARGE_INTEGER delay;

    // Let an already-published TRE finish. Only inspect the pinned context during stop.
    // The device can still own the QMI DMA after consuming the transport TRE.
    delay.QuadPart = -10000;
    do {
        if (InterlockedCompareExchange(&p->Bhi.HardwareGone, 0, 0))
            break;
        if (!channels[IpcrTx].Read.High && channels[IpcrTx].Read.Low == channels[IpcrTx].Write.Low) {
            consumed = TRUE;
            break;
        }
        (void)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    } while (Now100ns() < limit);
    SaveDword(m, L"MhiIpcrTxConsumedOnStop", consumed);
}

NTSTATUS
PeachIpcrSend(PEACH_DEVICE *p, const UCHAR *Data, ULONG Size, ULONGLONG Deadline)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    MHI_RING_CONTEXT *channels = m->Control.Va;
    MHI_TRE *tx = (MHI_TRE *)((PUCHAR)m->Control.Va + TxRingOffset);
    NTSTATUS status;
    ULONG i;

    if (!Size || Size > RxBytes || m->TxPending)
        return STATUS_INVALID_PARAMETER;
    for (;;) {
        if (Now100ns() >= Deadline)
            return STATUS_IO_TIMEOUT;
        status = PollIpcr(p);
        if (!NT_SUCCESS(status))
            return status;
        if ((m->StatusRegister & StateMask) == StateM0)
            break;
        WaitIpcrEvent(p);
    }
    if (PeachMhiStopped(p))
        return STATUS_CANCELLED;
    i = m->TxProducer;
    RtlCopyMemory(m->Tx.Va, Data, Size);
    tx[i].Pointer = (ULONGLONG)m->Tx.Logical.LowPart;
    tx[i].LengthOrCode = Size;
    tx[i].TypeAndChannel = TransferEot;
    m->TxPendingIndex = i;
    m->TxPending = TRUE;
    m->TxCompletion = 0;
    m->TxProducer = (i + 1) % TransferEntries;
    channels[IpcrTx].Write.Low = m->Control.Logical.LowPart + TxRingOffset + m->TxProducer * sizeof(MHI_TRE);
    KeMemoryBarrier();
    WriteAddress(p, ChannelDb + IpcrTx * 8, channels[IpcrTx].Write.Low);

    do {
        status = PollIpcr(p);
        if (status == STATUS_CANCELLED && m->TxPending)
            ObserveStoppedTx(p);
        if (!NT_SUCCESS(status) || !m->TxPending)
            return status;
        WaitIpcrEvent(p);
    } while (Now100ns() < Deadline);
    return STATUS_IO_TIMEOUT;
}

NTSTATUS
PeachIpcrReceive(PEACH_DEVICE *p, UCHAR *Data, ULONG *Size, ULONGLONG Deadline)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    PEACH_IPCR_PACKET *packet;
    NTSTATUS status;

    for (;;) {
        if (PeachMhiStopped(p))
            return STATUS_CANCELLED;
        if (m->InboxUsed)
            break;
        if (Now100ns() >= Deadline)
            return STATUS_IO_TIMEOUT;
        status = PollIpcr(p);
        if (!NT_SUCCESS(status))
            return status;
        if (!m->InboxUsed)
            WaitIpcrEvent(p);
    }
    packet = &m->Inbox[m->InboxHead];
    *Size = packet->Size;
    RtlCopyMemory(Data, packet->Data, *Size);
    m->InboxHead = (m->InboxHead + 1) % InboxCount;
    --m->InboxUsed;
    return STATUS_SUCCESS;
}

VOID
PeachMhiReinitialize(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    ULONG i;
    // PBL was verified by the reset owner. Preserve allocations and their
    // publication flags. Clear only transport state and the old dump area.
    RtlZeroMemory(m->Events, sizeof(m->Events));
    RtlZeroMemory(&m->InboxHead, sizeof(*m) - FIELD_OFFSET(PEACH_MHI_CONTEXT, InboxHead));
    m->Wake = m->CommandPending = m->RddmArmed = FALSE;
    m->TxPending = m->TxDoorbellPending = m->RxDoorbellPending = FALSE;
    m->SecondBoot = TRUE;
    m->RingsLive = FALSE; // owner 0.18.0.3: second boot crashed in DrainEvents (Events[i].Context NULL)
    RtlZeroMemory(m->Control.Va, m->Control.Size);
    RtlZeroMemory(m->Rx.Va, m->Rx.Size);
    RtlZeroMemory(m->Tx.Va, m->Tx.Size);
    for (i = 0; i < RddmSegments; ++i)
        RtlZeroMemory(m->Dump[i].Va, m->Dump[i].Size);
    KeMemoryBarrier();
}

static NTSTATUS
BootTransport(PEACH_DEVICE *p, PCWSTR *LastPhase)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    PCWSTR phase;
    NTSTATUS status;

    m->Start = Now100ns();
    phase = L"mhi-bhie-layout";
    Report(m, phase, STATUS_SUCCESS);
    status = PeachMhiStopped(p) ? STATUS_CANCELLED : STATUS_DEVICE_CONFIGURATION_ERROR;
    if (PeachMhiStopped(p) || p->Bhi.After.BhieOffset != BhieBase || ReadMmio(p, MhiBhieOffset) != BhieBase)
        goto done;

    // The stock trace and Linux both set up READY/M0 before dispatching BHIe in SBL.
    phase = L"mhi-wait-ready";
    Report(m, phase, STATUS_SUCCESS);
    status = WaitForStage(p, StageReady, 5000);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"mhi-request-m0";
    Report(m, phase, STATUS_SUCCESS);
    if (m->Key)
        SaveDword(m, L"MhiBeforeM0FlushStatus", (ULONG)ZwFlushKey(WdfRegistryWdmGetHandle(m->Key)));
    status = StartController(p);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"mhi-wait-sbl";
    Report(m, phase, STATUS_SUCCESS);
    status = WaitForStage(p, StageSbl, 5000);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"mhi-wait-m0";
    Report(m, phase, STATUS_SUCCESS);
    status = WaitForStage(p, StageM0, 5000);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"mhi-bhie-submit";
    Report(m, phase, STATUS_SUCCESS);
    if (m->Key)
        SaveDword(m, L"MhiBeforeBhieFlushStatus", (ULONG)ZwFlushKey(WdfRegistryWdmGetHandle(m->Key)));
    status = SubmitBhie(p);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"mhi-wait-bhie";
    Report(m, phase, STATUS_SUCCESS);
    status = WaitForStage(p, StageBhie, 10000);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"mhi-wait-amss";
    Report(m, phase, STATUS_SUCCESS);
    status = WaitForStage(p, StageMission, 10000);
    if (!NT_SUCCESS(status))
        goto done;

    if (m->SkipIpcr) {
        phase = L"mhi-observe-amss";
        Report(m, phase, STATUS_SUCCESS);
        status = WaitForStage(p, StageObserve, 1000);
        if (status == STATUS_IO_TIMEOUT) {
            phase = L"mhi-amss-observed";
            status = STATUS_SUCCESS;
        }
        goto done;
    }

    phase = L"mhi-open-ipcr20";
    Report(m, phase, STATUS_SUCCESS);
    status = StartChannel(p, IpcrTx, 0);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"mhi-open-ipcr21";
    Report(m, phase, STATUS_SUCCESS);
    status = StartChannel(p, IpcrRx, 1);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"mhi-wait-ipcr-rx";
    Report(m, phase, STATUS_SUCCESS);
    if (PeachMhiStopped(p)) {
        status = STATUS_CANCELLED;
        goto done;
    }
    PostReceive(p);
    status = STATUS_SUCCESS;

done:
    *LastPhase = phase;
    return status;
}

NTSTATUS
PeachMhiRestartTransport(PEACH_DEVICE *p)
{
    PCWSTR phase;
    NTSTATUS status = BootTransport(p, &phase);
    Report(p->Mhi, phase, status);
    return status;
}

VOID
PeachMhiRun(WDFDEVICE Device)
{
    PEACH_DEVICE *p = PeachGet(Device);
    PEACH_MHI_CONTEXT *m = p->Mhi;
    PCWSTR phase;
    NTSTATUS status = BootTransport(p, &phase);
    ULONG retry;

    // 0.21.6: IPCR channel 20/21 START intermittently gets no command completion (seen ~1 in 3 boots, also right
    // after a crash reboot). Instead of losing Wi-Fi for the whole boot: SoC global reset + fresh BHI + transport.
    for (retry = 1; retry <= 2 && status == STATUS_IO_TIMEOUT && !PeachMhiStopped(p) &&
                    (phase[13] == L'2') && !wcsncmp(phase, L"mhi-open-ipcr", 13); ++retry) {
        ULONG waitMs = 0;
        NTSTATUS rs;
        SaveDword(m, L"MhiIpcrRetry", retry);
        if (m->Key)
            ZwFlushKey(WdfRegistryWdmGetHandle(m->Key));
        rs = PeachBhiRestart(p, 1, &waitMs);
        p->Bhi.RestartAttempted = FALSE; // allow another retry / later restarts
        SaveDword(m, L"MhiIpcrRetryBhi", (ULONG)rs);
        SaveDword(m, L"MhiIpcrRetryWaitMs", waitMs);
        if (!NT_SUCCESS(rs))
            break;
        status = BootTransport(p, &phase);
        SaveDword(m, L"MhiIpcrRetryStatus", (ULONG)status);
    }

    if (!NT_SUCCESS(status) || m->SkipIpcr)
        goto done;
    if (p->Mode >= PeachWlfw) {
        phase = p->Mode >= PeachWmi ? L"mhi-wmi" : L"mhi-wlfw";
        SaveDword(m, L"MhiIpcrTxConsumedOnStop", FALSE);
        Report(m, phase, STATUS_SUCCESS);
        status = PeachWlfwRun(p, m->Key);
        if (NT_SUCCESS(status))
            phase = p->Mode >= PeachConnect ? L"mhi-connect-complete" :
                    p->Mode == PeachScan ? L"mhi-scan-complete" :
                    p->Mode == PeachWmi ? L"mhi-wmi-ready" : L"mhi-wlfw-ready";
        SaveDword(m, L"MhiIpcrTxCompletion", m->TxCompletion);
        SaveDword(m, L"MhiIpcrTxOutstanding", m->TxPending);
        goto done;
    }
    status = WaitForStage(p, StagePackets, 10000);
    if (status == STATUS_IO_TIMEOUT || NT_SUCCESS(status)) {
        phase = m->Packets ? L"mhi-ipcr-received" : L"mhi-ipcr-no-packet";
        if (m->Packets)
            status = STATUS_SUCCESS;
    }

done:
    if (m->SecondBoot && status == STATUS_DEVICE_NOT_CONNECTED)
        p->Bhi.RestartMmioUnsafe = TRUE;
    if (m->Wake && !PeachMhiStopped(p) && ReadMmio(p, MhiBhieOffset) == BhieBase &&
        (ReadMmio(p, MhiStatus) & (StateMask | MhiSystemError)) == StateM0)
        WriteAddress(p, WakeDb, 0);
    // Owner capture: keep the complete BHI block, including diagnostic words and the RDDM cookies.
    if (!PeachMhiStopped(p) && status != STATUS_DEVICE_NOT_CONNECTED) {
        ULONG regs[32], j;
        LARGE_INTEGER settle;
        settle.QuadPart = -3000000; // 300 ms
        (void)KeDelayExecutionThread(KernelMode, FALSE, &settle);
        if (!PeachMhiStopped(p) && ReadMmio(p, MhiBhieOffset) == BhieBase) {
            for (j = 0; j < RTL_NUMBER_OF(regs); ++j)
                regs[j] = ReadMmio(p, 0x100 + j * sizeof(ULONG));
            SaveValue(m, L"MhiBhiAtEnd", REG_BINARY, regs, sizeof(regs));
            SaveDword(m, L"MhiEndMhiStatus", ReadMmio(p, MhiStatus));
            SaveDword(m, L"MhiBhiAtEndValid", TRUE);
        }
    }
    Report(m, phase, status);
}

VOID
PeachMhiCleanup(PEACH_DEVICE *p)
{
    PEACH_MHI_CONTEXT *m = p->Mhi;
    ULONG i;

    if (!m)
        return;
    if (m->Key) {
        if (m->Exposed || m->RddmPublished)
            SaveDword(m, L"MhiDmaPinned", TRUE);
        (void)ZwFlushKey(WdfRegistryWdmGetHandle(m->Key));
        WdfRegistryClose(m->Key);
    }
    if (!m->BhiePublished) {
        for (i = 0; i < SegmentCount; ++i)
            PeachFreeDma(p, &m->Segments[i]);
        PeachFreeDma(p, &m->Vectors);
    }
    if (!m->Exposed) {
        PeachFreeDma(p, &m->Control);
        PeachFreeDma(p, &m->Rx);
        PeachFreeDma(p, &m->Tx);
    }
    if (m->Inbox)
        ExFreePoolWithTag(m->Inbox, 'niPN');
    if (m->Firmware) // owner 0.18.0.6
        ZwClose(m->Firmware);
    if (m->RddmPublished) {
        p->Bhi.Retained = TRUE;
    } else {
        for (i = 0; i < RddmSegments; ++i)
            PeachFreeDma(p, &m->Dump[i]);
        PeachFreeDma(p, &m->DumpVectors);
    }
    // A published context or vector may be owned by the chip until the next fresh boot.
    ExFreePoolWithTag(m, 'ihMN');
    p->Mhi = NULL;
}
