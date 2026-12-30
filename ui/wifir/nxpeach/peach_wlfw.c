#include <ntifs.h>
#include "nxpeach.h"

#define QRTR_CTRL_PORT 0xfffffffeUL
#define QRTR_BCAST_NODE 0xffffffffUL

enum {
    QrtrHeader = 32, QrtrControlBytes = 20, QrtrHost = 1, QrtrClientPort = 0x4000,
    QrtrEndpoint = 7,
    QrtrData = 1, QrtrHello = 2, QrtrBye = 3, QrtrNewServer = 4, QrtrDelServer = 5,
    QrtrDelClient = 6, QrtrResumeTx = 7, QrtrNewLookup = 10,
    QmiHeader = 7, QmiReq = 0, QmiResp = 2, QmiInd = 4, WlfwService = 0x45,
    WlfwIndRegister = 0x20, WlfwFwReady = 0x21, WlfwWlanMode = 0x22, WlfwWlanCfg = 0x23,
    WlfwCap = 0x24, WlfwBdf = 0x25, WlfwWlanIni = 0x2f,
    WlfwHostCap = 0x34, WlfwRequestMem = 0x35, WlfwRespondMem = 0x36,
    WlfwMemReady = 0x37, WlfwInitDone = 0x38, WlfwM3 = 0x3c, WlfwAux = 0x5a, WlfwTme = 0x5b,
    WlfwSoftSku = 0x60,
    WlfwCalDownload = 0x28, WlfwCalUpdate = 0x2a, WlfwCalDone = 0x3e, WlfwQdssMem = 0x3f,
    WlfwQdssConfig = 0x44, WlfwAntennaSwitch = 0x47, WlfwAntennaGrant = 0x48, TmeHardwareRestricted = 0x53,
    WlfwChunk = 6144, WlfwAssetLimit = 1024 * 1024, WlfwBdfLimit = 256 * 1024,
    WlfwMemSlots = 52, WlfwMemLimit = 64 * 1024 * 1024, WlfwLogLimit = 512,
    WlfwAlignment = 64 * 1024,
    TlvPrefix = 48, StageMs = 10000, ReadyMinMs = 20000, ReadyMs = 60000, RunMs = 120000, TxMs = 3000,
    BdfElf = 1, BdfRegdb = 4,
    TmeNotAttempted = 0, TmeMissing, TmeAccepted, TmeRejected, TmeRestrictedContinued
};

typedef struct {
    ULONG Ms, Outbound, Type, Id, Transaction, Size, Result, Error;
    UCHAR Tags[32];
    UCHAR Prefix[TlvPrefix];
} WLFW_LOG_ENTRY;

typedef struct {
    ULONG Type, Size, Address;
} WLFW_MEM_REQUEST;

typedef struct {
    PEACH_DEVICE *Device;
    WDFKEY Key;
    ULONGLONG Start, Budget;
    ULONG Server, Instance, QrtrRx, QrtrTx, LastControl;
    BOOLEAN Hello, MemRequested, MemReady, InitDone, FwReady, Response;
    BOOLEAN MemoryDelayed, AllowDelayedError;
    USHORT Transaction, PendingId, PendingTxn;
    ULONG ResponseSize, RequestSize, MemCount, LogCount, Board, TlvBytes;
    ULONG MemMaximum, MemAlign, ForceDelayed, MemAttempt, MemBytes;
    ULONG TmeContinue53, QdssConfig, CalIndications, ReadyWaitMs;
    ULONG AntennaSwitch, AntennaGrant, BoardOverride, TargetBoard, BoardAsset, HostCapAux;
    ULONG RestartPrep; // owner 0.18.0.5
    ULONG RestartMethod, FirstCount, FirstMemBytes, DeferredBytes, M3Bytes, AuxBytes, TmeBytes;
    ULONG BdfElf, SoftSku, SoftSkuBytes;
    WCHAR SoftSkuPathBuf[264];
    BOOLEAN SecondBoot, HasSoftSkuPath;
    WLFW_MEM_REQUEST FirstRequests[WlfwMemSlots];
    UCHAR DeferredPlan[1 + WlfwMemSlots * (9 + 2 * 13)];
    ULONG HostCapMlo; // owner 0.16.0.6: cnss2 PEACH host-cap MLO TLVs 0x21-0x26
    ULONG ColdBootCal, CalDoneCount, CalWaitMs; // owner 0.17.0.1: cnss2 CNSS_CALIBRATION pass before mission
    ULONG LastIndication, Indications, LastCalIndication, LastQdssIndication, ReadyWaitStart;
    ULONG LastResult, LastError, TmeOutcome;
    ULONGLONG Capabilities;
    WLFW_MEM_REQUEST Requests[WlfwMemSlots];
    PEACH_DMA Memory[WlfwMemSlots], M3, Aux, Tme, SoftSkuDma;
    BOOLEAN MemoryPublished, M3Published, AuxPublished, TmePublished, SoftSkuPublished;
    UCHAR Tx[PEACH_IPCR_BYTES], Rx[PEACH_IPCR_BYTES], Reply[PEACH_IPCR_BYTES];
    UCHAR Chunk[WlfwChunk + sizeof(USHORT)];
    WLFW_LOG_ENTRY Log[WlfwLogLimit];
} WLFW_CONTEXT;

C_ASSERT(sizeof(WLFW_LOG_ENTRY) == 112);
C_ASSERT(sizeof(WLFW_MEM_REQUEST) == 12);
C_ASSERT(QrtrHeader + QmiHeader + WlfwChunk + 64 < PEACH_IPCR_BYTES);

static ULONG
Get32(const UCHAR *Data)
{
    ULONG value;
    RtlCopyMemory(&value, Data, sizeof(value));
    return value;
}

static USHORT
Get16(const UCHAR *Data)
{
    USHORT value;
    RtlCopyMemory(&value, Data, sizeof(value));
    return value;
}

static ULONGLONG
Get64(const UCHAR *Data)
{
    ULONGLONG value;
    RtlCopyMemory(&value, Data, sizeof(value));
    return value;
}

static VOID
Put32(UCHAR *Data, ULONG Value)
{
    RtlCopyMemory(Data, &Value, sizeof(Value));
}

static VOID
Put16(UCHAR *Data, USHORT Value)
{
    RtlCopyMemory(Data, &Value, sizeof(Value));
}

static ULONGLONG
Clock100ns(VOID)
{
    ULONG64 qpc;
    return KeQueryInterruptTimePrecise(&qpc);
}

static ULONGLONG
Until(WLFW_CONTEXT *w, ULONG Milliseconds)
{
    return min(w->Budget, Clock100ns() + (ULONGLONG)Milliseconds * 10000);
}

static VOID
Save(WLFW_CONTEXT *w, PCWSTR Name, ULONG Type, const VOID *Value, ULONG Size)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, Name);
    (void)WdfRegistryAssignValue(w->Key, &name, Type, Size, (PVOID)Value);
}

static VOID
Dword(WLFW_CONTEXT *w, PCWSTR Name, ULONG Value)
{
    Save(w, Name, REG_DWORD, &Value, sizeof(Value));
}

// owner 0.18.0.3: a crash after a lazy registry write loses it; flush at restart milestones.
static VOID
FlushedDword(WLFW_CONTEXT *w, PCWSTR Name, ULONG Value)
{
    Dword(w, Name, Value);
    (void)ZwFlushKey(WdfRegistryWdmGetHandle(w->Key));
}

static NTSTATUS
ReadOption(WLFW_CONTEXT *w, PCWSTR Name, ULONG Default, ULONG *Value)
{
    UNICODE_STRING name;
    NTSTATUS status;

    RtlInitUnicodeString(&name, Name);
    status = WdfRegistryQueryULong(w->Key, &name, Value);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        *Value = Default;
        return STATUS_SUCCESS;
    }
    return status;
}

static NTSTATUS
MemoryOptions(WLFW_CONTEXT *w)
{
    NTSTATUS status = ReadOption(w, L"QmiMemMax", 0xafffffffUL, &w->MemMaximum);

    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiMemAlign", WlfwAlignment, &w->MemAlign);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiForceDelayed", 0, &w->ForceDelayed);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiTmeContinue53", 1, &w->TmeContinue53);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiQdssConfig", 1, &w->QdssConfig);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiCalIndications", 1, &w->CalIndications);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiReadyWaitMs", ReadyMs, &w->ReadyWaitMs);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiHostCapMlo", 0, &w->HostCapMlo); // owner 0.16.0.6
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiAntennaSwitch", 0, &w->AntennaSwitch);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiAntennaGrant", 0, &w->AntennaGrant);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiBoardIdOverride", MAXULONG, &w->BoardOverride);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiBoardAssetOverride", MAXULONG, &w->BoardAsset);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiHostCapAux", 0, &w->HostCapAux);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"QmiColdBootCal", w->Device->Mode >= PeachScan ? 4 : 0, &w->ColdBootCal); // owner 0.17.0.1
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"W5BdfElf", 0, &w->BdfElf);
    if (NT_SUCCESS(status))
        status = ReadOption(w, L"W5SoftSku", 0, &w->SoftSku);
    Dword(w, L"W5EffectiveBdfElf", w->BdfElf);
    Dword(w, L"W5EffectiveSoftSku", w->SoftSku);
    if (NT_SUCCESS(status) && w->SoftSku == 1) {
        UNICODE_STRING name;
        WCHAR rawBuf[256];
        ULONG bytes = 0, type = 0;
        RtlInitUnicodeString(&name, L"W5SoftSkuPath");
        if (NT_SUCCESS(WdfRegistryQueryValue(w->Key, &name, sizeof(rawBuf), rawBuf, &bytes, &type)) &&
            type == REG_SZ && (bytes % sizeof(WCHAR)) == 0 && bytes >= 4 * sizeof(WCHAR) &&
            rawBuf[bytes / sizeof(WCHAR) - 1] == UNICODE_NULL) {
            ULONG chars = bytes / sizeof(WCHAR);
            if (chars >= 5 && rawBuf[0] == L'\\' && rawBuf[1] == L'?' && rawBuf[2] == L'?' && rawBuf[3] == L'\\') {
                RtlCopyMemory(w->SoftSkuPathBuf, rawBuf, bytes);
                w->HasSoftSkuPath = TRUE;
            } else if (((rawBuf[0] >= L'A' && rawBuf[0] <= L'Z') || (rawBuf[0] >= L'a' && rawBuf[0] <= L'z')) &&
                       rawBuf[1] == L':' && rawBuf[2] == L'\\') {
                RtlCopyMemory(w->SoftSkuPathBuf, L"\\??\\", 4 * sizeof(WCHAR));
                RtlCopyMemory(w->SoftSkuPathBuf + 4, rawBuf, bytes);
                w->HasSoftSkuPath = TRUE;
            }
        }
    }
    Dword(w, L"QmiEffectiveAntennaSwitch", w->AntennaSwitch);
    Dword(w, L"QmiEffectiveAntennaGrant", w->AntennaGrant);
    Dword(w, L"QmiEffectiveBoardIdOverride", w->BoardOverride);
    Dword(w, L"QmiEffectiveBoardAssetOverride", w->BoardAsset);
    Dword(w, L"QmiEffectiveHostCapAux", w->HostCapAux);
    Dword(w, L"QmiEffectiveHostCapMlo", w->HostCapMlo); // owner 0.16.0.6
    if (NT_SUCCESS(status) && w->ColdBootCal == 4)
        status = ReadOption(w, L"QmiRestartMethod", 1, &w->RestartMethod);
    Dword(w, L"QmiEffectiveRestartMethod", w->RestartMethod);
    (void)ReadOption(w, L"QmiRestartPrep", 0, &w->RestartPrep); // owner 0.18.0.5: Linux sw_reset steps (bitmask)
    w->RestartPrep &= 0xff;
    Dword(w, L"QmiEffectiveRestartPrep", w->RestartPrep);
    Dword(w, L"QmiEffectiveColdBootCal", w->ColdBootCal); // owner 0.17.0.1
    Dword(w, L"QmiEffectiveMemMax", w->MemMaximum);
    Dword(w, L"QmiEffectiveMemAlign", w->MemAlign);
    Dword(w, L"QmiEffectiveForceDelayed", w->ForceDelayed);
    Dword(w, L"QmiEffectiveTmeContinue53", w->TmeContinue53);
    Dword(w, L"QmiEffectiveQdssConfig", w->QdssConfig);
    Dword(w, L"QmiEffectiveCalIndications", w->CalIndications);
    Dword(w, L"QmiEffectiveReadyWaitMs", w->ReadyWaitMs);
    if (!NT_SUCCESS(status))
        return status;
    if ((w->MemMaximum != 0xafffffffUL && w->MemMaximum != MAXULONG) ||
        (w->MemAlign != PAGE_SIZE && w->MemAlign != WlfwAlignment) || w->ForceDelayed > 1 ||
        w->TmeContinue53 > 1 || w->QdssConfig > 1 || w->CalIndications > 1 || w->HostCapMlo > 1 ||
        w->AntennaSwitch > 1 || w->HostCapAux > 1 || w->ColdBootCal > 4 ||
        w->BdfElf > 1 || w->SoftSku > 1 ||
        (w->ColdBootCal == 4 && (w->Device->Mode < PeachWmi || !w->CalIndications ||
                                 w->RestartMethod < 1 || w->RestartMethod > 2)) ||
        (w->BoardOverride != MAXULONG && w->BoardOverride > 0xffff) ||
        (w->BoardAsset != MAXULONG && w->BoardAsset > 0xffff) ||
        w->ReadyWaitMs < ReadyMinMs || w->ReadyWaitMs > ReadyMs)
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}

static VOID
Phase(WLFW_CONTEXT *w, PCWSTR Name)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, Name);
    Save(w, L"QmiPhase", REG_SZ, Name, name.Length + sizeof(WCHAR));
    if (w->SecondBoot)
        Save(w, L"QmiSecondPhase", REG_SZ, Name, name.Length + sizeof(WCHAR));
    Dword(w, L"QmiMessageCount", w->LogCount);
    if (w->LogCount)
        Save(w, L"QmiMessages", REG_BINARY, w->Log, w->LogCount * sizeof(*w->Log));
}

static VOID
Text(WLFW_CONTEXT *w, PCWSTR Name, const UCHAR *Data, ULONG Size)
{
    WCHAR value[129];
    ULONG i;

    Size = min(Size, (ULONG)RTL_NUMBER_OF(value) - 1);
    for (i = 0; i < Size && Data[i]; ++i)
        value[i] = Data[i] >= 0x20 && Data[i] <= 0x7e ? Data[i] : L'?';
    value[i] = 0;
    Save(w, Name, REG_SZ, value, (i + 1) * sizeof(WCHAR));
}

static const UCHAR *
FindTlv(const UCHAR *Data, ULONG Bytes, UCHAR Tag, ULONG *Length)
{
    while (Bytes >= 3) {
        ULONG size = Get16(Data + 1);
        if (size > Bytes - 3)
            break;
        if (*Data == Tag) {
            *Length = size;
            return Data + 3;
        }
        Bytes -= size + 3;
        Data += size + 3;
    }
    *Length = 0;
    return NULL;
}

static NTSTATUS
LogQmi(WLFW_CONTEXT *w, BOOLEAN Tx, const UCHAR *Data, ULONG Bytes, ULONG *Result)
{
    WLFW_LOG_ENTRY *entry;
    const UCHAR *p;
    ULONG size, n, left;

    if (w->LogCount == WlfwLogLimit)
        return STATUS_LOG_FULL;
    entry = &w->Log[w->LogCount++];
    entry->Ms = (ULONG)((Clock100ns() - w->Start) / 10000);
    entry->Outbound = Tx;
    entry->Result = entry->Error = MAXULONG;
    entry->Size = Bytes;
    entry->Type = Bytes ? Data[0] : MAXULONG;
    entry->Transaction = Bytes >= 3 ? Get16(Data + 1) : MAXULONG;
    entry->Id = Bytes >= 5 ? Get16(Data + 3) : MAXULONG;
    if (Bytes < QmiHeader || Get16(Data + 5) != Bytes - QmiHeader)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    p = Data + QmiHeader;
    left = Bytes - QmiHeader;
    RtlCopyMemory(entry->Prefix, p, min(left, (ULONG)sizeof(entry->Prefix)));
    while (left) {
        if (left < 3)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        size = Get16(p + 1);
        if (size > left - 3)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        n = *p;
        entry->Tags[n / 8] |= (UCHAR)(1U << (n % 8));
        if (entry->Type == QmiResp && n == 2 && size == 4) {
            if (entry->Result != MAXULONG)
                return STATUS_DEVICE_PROTOCOL_ERROR;
            entry->Result = Get16(p + 3);
            entry->Error = Get16(p + 5);
        }
        left -= size + 3;
        p += size + 3;
    }
    *Result = entry->Result;
    return STATUS_SUCCESS;
}

static VOID
AddTlv(WLFW_CONTEXT *w, UCHAR Tag, const VOID *Value, USHORT Size)
{
    UCHAR *p = w->Tx + QrtrHeader + QmiHeader + w->TlvBytes;
    p[0] = Tag;
    Put16(p + 1, Size);
    RtlCopyMemory(p + 3, Value, Size);
    w->TlvBytes += 3 + Size;
}

static VOID
ByteTlv(WLFW_CONTEXT *w, UCHAR Tag, UCHAR Value)
{
    AddTlv(w, Tag, &Value, sizeof(Value));
}

static VOID
DwordTlv(WLFW_CONTEXT *w, UCHAR Tag, ULONG Value)
{
    AddTlv(w, Tag, &Value, sizeof(Value));
}

static NTSTATUS
SendFrame(WLFW_CONTEXT *w, ULONG Type, ULONG FromPort, ULONG Node, ULONG ToPort, ULONG Bytes,
          ULONGLONG Deadline)
{
    ULONG padded = (Bytes + 3) & ~3UL;

    Put32(w->Tx + 0, 1);
    Put32(w->Tx + 4, Type);
    Put32(w->Tx + 8, QrtrHost);
    Put32(w->Tx + 12, FromPort);
    Put32(w->Tx + 16, 0);
    Put32(w->Tx + 20, Bytes);
    Put32(w->Tx + 24, Node);
    Put32(w->Tx + 28, ToPort);
    RtlZeroMemory(w->Tx + QrtrHeader + Bytes, padded - Bytes);
    ++w->QrtrTx;
    return PeachIpcrSend(w->Device, w->Tx, QrtrHeader + padded, min(Deadline, Until(w, TxMs)));
}

static NTSTATUS
SendControl(WLFW_CONTEXT *w, ULONG Type, ULONG FromPort, ULONG ToPort,
            ULONG First, ULONG Second, ULONGLONG Deadline)
{
    UCHAR *payload = w->Tx + QrtrHeader;
    RtlZeroMemory(payload, QrtrControlBytes);
    Put32(payload, Type);
    Put32(payload + 4, First);
    Put32(payload + 8, Second);
    return SendFrame(w, Type, FromPort, QrtrEndpoint, ToPort, QrtrControlBytes, Deadline);
}

static NTSTATUS
HandleQmi(WLFW_CONTEXT *w, const UCHAR *Data, ULONG Bytes)
{
    const UCHAR *payload;
    ULONG result, id, txn, size;
    NTSTATUS status = LogQmi(w, FALSE, Data, Bytes, &result);

    if (!NT_SUCCESS(status))
        return status;
    payload = Data + QmiHeader;
    id = Get16(Data + 3);
    txn = Get16(Data + 1);
    size = Bytes - QmiHeader;
    if (Data[0] == QmiResp) {
        if (txn != w->PendingTxn || id != w->PendingId || !w->PendingTxn)
            return STATUS_SUCCESS;
        if (result == MAXULONG)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        RtlCopyMemory(w->Reply, payload, size);
        w->ResponseSize = size;
        w->Response = TRUE;
        w->LastResult = result;
        w->LastError = w->Log[w->LogCount - 1].Error;
        // ath12k accepts a failed result with error 0 only for the empty response.
        if (result && !(w->AllowDelayedError && w->Log[w->LogCount - 1].Error == 0))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        return STATUS_SUCCESS;
    }
    if (Data[0] != QmiInd)
        return STATUS_SUCCESS;
    w->LastIndication = id;
    ++w->Indications;
    switch (id) {
    case WlfwRequestMem:
        if (w->MemRequested || (w->MemoryPublished && !w->SecondBoot) ||
            (w->MemAttempt && !w->MemoryDelayed))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        payload = FindTlv(payload, size, 1, &size);
        if (!payload || !size || size > 1 + WlfwMemSlots * (9 + 2 * 13))
            return STATUS_DEVICE_PROTOCOL_ERROR;
        // The largest WLFW request is 52 entries, with up to two 13-byte subregions each.
        RtlCopyMemory(w->Chunk, payload, size);
        w->RequestSize = size;
        w->MemRequested = TRUE;
        break;
    case WlfwMemReady:
        w->MemReady = TRUE;
        break;
    case WlfwInitDone:
        w->InitDone = TRUE;
        break;
    case WlfwFwReady:
        w->FwReady = TRUE;
        break;
    case WlfwCalDownload:
    case WlfwCalUpdate:
    case WlfwCalDone:
        if (id == WlfwCalDone)
            ++w->CalDoneCount; // owner 0.17.0.1
        w->LastCalIndication = id;
        break;
    case WlfwQdssMem:
        w->LastQdssIndication = id;
        break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
HandleControl(WLFW_CONTEXT *w, ULONG Type, const UCHAR *Data, ULONG Bytes, ULONGLONG Deadline)
{
    ULONG node, port, instance;
    NTSTATUS status;

    if (Bytes < 4 || Get32(Data) != Type)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    w->LastControl = Type;
    switch (Type) {
    case QrtrHello:
        if (w->Hello)
            break;
        status = SendControl(w, QrtrHello, QRTR_CTRL_PORT, QRTR_CTRL_PORT, 0, 0, Deadline);
        if (!NT_SUCCESS(status))
            return status;
        w->Hello = TRUE;
        Dword(w, L"QmiQrtrHello", TRUE);
        // Linux's lookup is local to its name server. Register the corresponding
        // remote lookup too, while independently matching local NEW_SERVER notices.
        return SendControl(w, QrtrNewLookup, QrtrClientPort, QRTR_CTRL_PORT, WlfwService, 0x101, Deadline);
    case QrtrNewServer:
    case QrtrDelServer:
        if (Bytes < QrtrControlBytes)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        instance = Get32(Data + 8);
        node = Get32(Data + 12);
        port = Get32(Data + 16);
        if (Get32(Data + 4) != WlfwService || (instance & 0xff) != 1 ||
            node != QrtrEndpoint || !port || port >= QRTR_CTRL_PORT)
            break;
        if (Type == QrtrDelServer && port == w->Server) {
            w->Server = 0;
            return STATUS_CONNECTION_RESET;
        }
        if (Type == QrtrNewServer && !w->Server) {
            w->Server = port;
            w->Instance = instance;
        }
        break;
    case QrtrBye:
        w->Server = 0;
        return STATUS_CONNECTION_RESET;
    case QrtrDelClient:
        if (Bytes < 12)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        node = Get32(Data + 4);
        port = Get32(Data + 8);
        if ((node == QrtrEndpoint && port && port == w->Server) ||
            (node == QrtrHost && port == QrtrClientPort)) {
            w->Server = 0;
            return STATUS_CONNECTION_RESET;
        }
        break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
Pump(WLFW_CONTEXT *w, ULONGLONG Deadline)
{
    ULONG bytes, header, srcNode, srcPort, dstNode, dstPort, type, len, confirm;
    NTSTATUS status = PeachIpcrReceive(w->Device, w->Rx, &bytes, Deadline);

    if (!NT_SUCCESS(status))
        return status;
    if (Clock100ns() >= Deadline)
        return STATUS_IO_TIMEOUT;
    if (!bytes)
        return STATUS_SUCCESS;
    if (bytes >= QrtrHeader && Get32(w->Rx) == 1) {
        header = QrtrHeader;
        type = Get32(w->Rx + 4);
        srcNode = Get32(w->Rx + 8);
        srcPort = Get32(w->Rx + 12);
        confirm = Get32(w->Rx + 16);
        len = Get32(w->Rx + 20);
        dstNode = Get32(w->Rx + 24);
        dstPort = Get32(w->Rx + 28);
    } else if (bytes >= 16 && w->Rx[0] == 3) {
        header = 16 + w->Rx[3];
        type = w->Rx[1];
        confirm = w->Rx[2] & 1;
        len = Get32(w->Rx + 4);
        srcNode = Get16(w->Rx + 8);
        srcPort = Get16(w->Rx + 10);
        dstNode = Get16(w->Rx + 12);
        dstPort = Get16(w->Rx + 14);
        if (dstPort >= 0xfffe)
            dstPort = QRTR_CTRL_PORT;
        if (dstNode == 0xffff)
            dstNode = QRTR_BCAST_NODE;
    } else {
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    if (header > bytes || len > bytes - header || ((len + 3) & ~3UL) != bytes - header)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    if (srcNode != QrtrEndpoint || (dstNode != QrtrHost && dstNode != QRTR_BCAST_NODE))
        return STATUS_SUCCESS;
    ++w->QrtrRx;
    if (type == QrtrResumeTx)
        return STATUS_SUCCESS;
    if (type != QrtrData) {
        if (dstPort != QRTR_CTRL_PORT && dstPort != QrtrClientPort)
            return STATUS_SUCCESS;
        return HandleControl(w, type, w->Rx + header, len, Deadline);
    }
    if (dstPort != QrtrClientPort || !srcPort)
        return STATUS_SUCCESS;
    if (confirm) {
        status = SendControl(w, QrtrResumeTx, dstPort, srcPort, QrtrHost, dstPort, Deadline);
        if (!NT_SUCCESS(status))
            return status;
    }
    if (!w->Server || srcPort != w->Server)
        return STATUS_SUCCESS;
    return HandleQmi(w, w->Rx + header, len);
}

static NTSTATUS
Request(WLFW_CONTEXT *w, USHORT Id)
{
    UCHAR *qmi = w->Tx + QrtrHeader;
    ULONGLONG deadline = Until(w, StageMs);
    ULONG bytes = QmiHeader + w->TlvBytes, ignored;
    NTSTATUS status;

    if (!w->Server || PeachMhiStopped(w->Device))
        return STATUS_CANCELLED;
    if (Clock100ns() >= deadline)
        return STATUS_IO_TIMEOUT;
    w->PendingId = Id;
    w->PendingTxn = ++w->Transaction;
    w->Response = FALSE;
    w->ResponseSize = 0;
    w->LastResult = w->LastError = MAXULONG;
    qmi[0] = QmiReq;
    Put16(qmi + 1, w->PendingTxn);
    Put16(qmi + 3, Id);
    Put16(qmi + 5, (USHORT)w->TlvBytes);
    w->TlvBytes = 0;
    status = LogQmi(w, TRUE, qmi, bytes, &ignored);
    if (NT_SUCCESS(status))
        status = SendFrame(w, QrtrData, QrtrClientPort, QrtrEndpoint, w->Server, bytes, deadline);
    while (NT_SUCCESS(status) && !w->Response)
        status = Pump(w, deadline);
    w->PendingTxn = 0;
    return status;
}

static NTSTATUS
ParseMemory(WLFW_CONTEXT *w)
{
    const UCHAR *p = w->Chunk + 1;
    ULONG i, j, left = w->RequestSize - 1, total = 0, count = w->Chunk[0];

    w->MemCount = 0;
    w->MemBytes = 0;
    RtlZeroMemory(w->Requests, sizeof(w->Requests));
    if (!count || count > WlfwMemSlots)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    w->MemCount = count;
    for (i = 0; i < count; ++i) {
        ULONG config, size, type, allocated;
        if (left < 9)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        size = w->Requests[i].Size = Get32(p);
        type = w->Requests[i].Type = Get32(p + 4);
        config = p[8];
        if (!size || size > WlfwMemLimit || config > 2 || left < 9 + config * 13)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        allocated = (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        if (allocated > WlfwMemLimit - total)
            return STATUS_INVALID_BUFFER_SIZE;
        // Cold host-backed DDR, BDF/M3/CAL/DPD, MLO, pageable and LPASS.
        // MSA and secure subregions need platform provisioning, not RAM from this allocator.
        if (!((type >= 1 && type <= 5) || type == 8 || type == 9 || type == 0xb))
            return STATUS_NOT_SUPPORTED;
        p += 9;
        left -= 9 + config * 13;
        for (j = 0; j < config; ++j, p += 13) {
            ULONGLONG offset = Get64(p);
            if (p[12] || offset > size || Get32(p + 8) > size - offset)
                return STATUS_NOT_SUPPORTED;
        }
        total += allocated;
    }
    if (left)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    return STATUS_SUCCESS;
}

static VOID
FreeUnpublishedMemory(WLFW_CONTEXT *w)
{
    ULONG i;

    for (i = 0; i < w->MemCount; ++i) {
        PeachFreeDma(w->Device, &w->Memory[i]);
        w->Requests[i].Address = 0;
    }
    w->MemBytes = 0;
}

static NTSTATUS
AllocateMemory(WLFW_CONTEXT *w)
{
    ULONG i, size, padding, available, mask = w->MemAlign - 1;
    PEACH_DMA *raw;
    NTSTATUS status;

    for (i = 0; i < w->MemCount; ++i) {
        size = (w->Requests[i].Size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        available = WlfwMemLimit - w->MemBytes;
        raw = &w->Memory[i];
        if (PeachMhiStopped(w->Device))
            return STATUS_CANCELLED;
        if (size > available)
            return STATUS_INSUFFICIENT_RESOURCES;
        status = PeachAllocateDmaCapped(w->Device, raw, size, w->MemMaximum);
        if (NT_SUCCESS(status) && (raw->Logical.LowPart & mask)) {
            PeachFreeDma(w->Device, raw);
            padding = w->MemAlign - PAGE_SIZE;
            if (padding > available - size)
                return STATUS_INSUFFICIENT_RESOURCES;
            status = PeachAllocateDmaCapped(w->Device, raw, size + padding, w->MemMaximum);
        }
        if (!NT_SUCCESS(status))
            return status;
        w->MemBytes += raw->Size;
        // Publish the aligned subrange, retaining the original tuple for cleanup.
        w->Requests[i].Address = (ULONG)(((ULONGLONG)raw->Logical.QuadPart + mask) & ~(ULONGLONG)mask);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
SendMemory(WLFW_CONTEXT *w)
{
    ULONG i;
    UCHAR response[1 + WlfwMemSlots * 17];

    response[0] = (UCHAR)w->MemCount;
    for (i = 0; i < w->MemCount; ++i) {
        UCHAR *entry = response + 1 + i * 17;
        Put32(entry, w->Requests[i].Address);
        Put32(entry + 4, 0);
        Put32(entry + 8, w->Requests[i].Size);
        Put32(entry + 12, w->Requests[i].Type);
        entry[16] = 0; // New allocation, no contents to restore.
    }
    AddTlv(w, 1, response, (USHORT)(1 + w->MemCount * 17));
    KeMemoryBarrier();
    w->MemoryPublished = TRUE;
    return Request(w, WlfwRespondMem);
}

static NTSTATUS
WaitMemoryRequest(WLFW_CONTEXT *w)
{
    ULONGLONG deadline = Until(w, StageMs);
    NTSTATUS status;

    while (!w->MemRequested && !w->MemReady) {
        status = Pump(w, deadline);
        if (!NT_SUCCESS(status))
            return status;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
RespondRetainedMemory(WLFW_CONTEXT *w)
{
    ULONG i, j;
    ULONGLONG matched = 0;
    NTSTATUS status;
    const UCHAR zeroSegments = 0;

    // Replay the original empty response only for the identical large
    // request that the first boot deferred. No second-pass allocations.
    if (w->DeferredBytes && w->RequestSize == w->DeferredBytes &&
        RtlCompareMemory(w->Chunk, w->DeferredPlan, w->DeferredBytes) == w->DeferredBytes) {
        w->MemRequested = FALSE;
        w->MemoryDelayed = TRUE;
        Phase(w, L"wlfw-second-delay-memory");
        AddTlv(w, 1, &zeroSegments, sizeof(zeroSegments));
        w->AllowDelayedError = TRUE;
        status = Request(w, WlfwRespondMem);
        w->AllowDelayedError = FALSE;
        if (!NT_SUCCESS(status))
            return status;
        status = WaitMemoryRequest(w);
        if (!NT_SUCCESS(status) || !w->MemRequested)
            return NT_SUCCESS(status) ? STATUS_DEVICE_PROTOCOL_ERROR : status;
    }

    w->MemRequested = w->MemoryDelayed = FALSE;
    w->MemAttempt = 1;
    status = ParseMemory(w);
    w->MemBytes = w->FirstMemBytes;
    Dword(w, L"QmiSecondMemCount", w->MemCount);
    if (w->MemCount)
        Save(w, L"QmiSecondMemPlan", REG_BINARY, w->Requests, w->MemCount * sizeof(*w->Requests));
    if (!NT_SUCCESS(status))
        return status;
    if (w->MemCount != w->FirstCount)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    for (i = 0; i < w->MemCount; ++i) {
        for (j = 0; j < w->FirstCount; ++j) {
            if (!(matched & (1ULL << j)) && w->Requests[i].Type == w->FirstRequests[j].Type &&
                w->Requests[i].Size == w->FirstRequests[j].Size)
                break;
        }
        if (j == w->FirstCount)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        matched |= 1ULL << j;
        w->Requests[i].Address = w->FirstRequests[j].Address;
    }
    Save(w, L"QmiSecondMemPlan", REG_BINARY, w->Requests, w->MemCount * sizeof(*w->Requests));
    Phase(w, L"wlfw-second-respond-memory");
    status = SendMemory(w);
    if (NT_SUCCESS(status))
        Dword(w, L"QmiCalReused", 1);
    return status;
}

static NTSTATUS
RespondMemory(WLFW_CONTEXT *w)
{
    const UCHAR zeroSegments = 0;
    NTSTATUS status;

    for (w->MemAttempt = 1; w->MemAttempt <= 2; ++w->MemAttempt) {
        w->MemRequested = FALSE;
        Phase(w, w->MemAttempt == 1 ? L"wlfw-respond-memory" : L"wlfw-respond-memory-retry");
        status = ParseMemory(w);
        if (NT_SUCCESS(status)) {
            status = w->MemAttempt == 1 && w->ForceDelayed ? STATUS_INSUFFICIENT_RESOURCES :
                                                             AllocateMemory(w);
        }
        Dword(w, L"QmiMemAttempts", w->MemAttempt);
        Dword(w, w->MemAttempt == 1 ? L"QmiMemCount1" : L"QmiMemCount2", w->MemCount);
        Dword(w, w->MemAttempt == 1 ? L"QmiMemStatus1" : L"QmiMemStatus2", (ULONG)status);
        if (w->MemCount) {
            Save(w, w->MemAttempt == 1 ? L"QmiMemPlan1" : L"QmiMemPlan2", REG_BINARY,
                 w->Requests, w->MemCount * sizeof(*w->Requests));
        }
        if (NT_SUCCESS(status))
            return SendMemory(w);
        if (w->MemAttempt == 2 || status != STATUS_INSUFFICIENT_RESOURCES)
            return status;

        if (w->ColdBootCal == 4) {
            w->DeferredBytes = w->RequestSize;
            RtlCopyMemory(w->DeferredPlan, w->Chunk, w->DeferredBytes);
        }
        FreeUnpublishedMemory(w);
        w->MemoryDelayed = TRUE;
        Dword(w, L"QmiMemoryDelayed", TRUE);
        Phase(w, L"wlfw-delay-memory");
        AddTlv(w, 1, &zeroSegments, sizeof(zeroSegments));
        w->AllowDelayedError = TRUE;
        status = Request(w, WlfwRespondMem);
        w->AllowDelayedError = FALSE;
        if (!NT_SUCCESS(status))
            return status;
        Phase(w, L"wlfw-wait-memory-retry");
        status = WaitMemoryRequest(w);
        if (!NT_SUCCESS(status))
            return status;
        if (!w->MemRequested || w->MemReady)
            return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    return STATUS_DEVICE_PROTOCOL_ERROR;
}

static NTSTATUS
ReadCaps(WLFW_CONTEXT *w)
{
    const UCHAR *p;
    ULONG size;
    NTSTATUS status = Request(w, WlfwCap);

    if (!NT_SUCCESS(status))
        return status;
    p = FindTlv(w->Reply, w->ResponseSize, 0x10, &size);
    if (p && size == 8) {
        Dword(w, L"QmiChipId", Get32(p));
        Dword(w, L"QmiChipFamily", Get32(p + 4));
    }
    p = FindTlv(w->Reply, w->ResponseSize, 0x11, &size);
    if (p && size == 4)
        w->Board = Get32(p);
    else
        w->Board = 0xff; // owner 0.8.0.2: like ath11k/ath12k, no board_info TLV -> board id 0xFF (bdwlan.eff)
    w->TargetBoard = w->Board;
    Dword(w, L"QmiTargetBoardId", w->TargetBoard);
    if (w->BoardAsset == MAXULONG)
        w->BoardAsset = w->Board;
    if (w->BoardOverride != MAXULONG)
        w->Board = w->BoardOverride;
    Dword(w, L"QmiBoardId", w->Board);
    Dword(w, L"QmiBoardAssetId", w->BoardAsset);
    p = FindTlv(w->Reply, w->ResponseSize, 0x12, &size);
    if (p && size == 4)
        Dword(w, L"QmiSocId", Get32(p));
    p = FindTlv(w->Reply, w->ResponseSize, 0x13, &size);
    if (p && size >= 4) {
        Dword(w, L"QmiFwVersion", Get32(p));
        if (size > 4 && p[4] <= size - 5)
            Text(w, L"QmiFwTimestamp", p + 5, p[4]);
    }
    p = FindTlv(w->Reply, w->ResponseSize, 0x14, &size);
    if (p)
        Text(w, L"QmiFwBuildId", p, size);
    p = FindTlv(w->Reply, w->ResponseSize, 0x1a, &size);
    if (p && size == 8)
        w->Capabilities = Get64(p);
    Save(w, L"QmiFwCapabilities", REG_QWORD, &w->Capabilities, sizeof(w->Capabilities));
    p = FindTlv(w->Reply, w->ResponseSize, 0x1c, &size);
    if (p && size >= 16) {
        w->Device->CmemBase = (ULONG)Get64(p);
        w->Device->CmemSize = (ULONG)Get64(p + 8);
    }
    Dword(w, L"QmiCmemBase", w->Device->CmemBase);
    Dword(w, L"QmiCmemSize", w->Device->CmemSize);
    p = FindTlv(w->Reply, w->ResponseSize, 0x22, &size);
    Dword(w, L"QmiOlCprBytes", size);
    if (p && size)
        Save(w, L"QmiOlCpr", REG_BINARY, p, size);
    PeachAopVotes(w->Key, p, p ? size : 0); // before TME-L, like Android
    return w->Board <= 0xffff ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

static NTSTATUS
OpenAsset(PCWSTR Path, ULONG Limit, HANDLE *File, ULONG *Size)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attr;
    IO_STATUS_BLOCK iosb;
    FILE_STANDARD_INFORMATION info;
    NTSTATUS status;

    RtlInitUnicodeString(&name, Path);
    InitializeObjectAttributes(&attr, &name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenFile(File, FILE_READ_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attr, &iosb,
                        FILE_SHARE_READ, FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(status))
        return status;
    status = ZwQueryInformationFile(*File, &iosb, &info, sizeof(info), FileStandardInformation);
    if (NT_SUCCESS(status)) {
        if (info.EndOfFile.QuadPart <= 0 || info.EndOfFile.QuadPart > Limit)
            status = STATUS_INVALID_IMAGE_FORMAT;
        else
            *Size = (ULONG)info.EndOfFile.QuadPart;
    }
    if (!NT_SUCCESS(status))
        ZwClose(*File);
    return status;
}

static NTSTATUS
ReadAsset(HANDLE File, ULONG Offset, PVOID Data, ULONG Size)
{
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER position;
    NTSTATUS status;

    position.QuadPart = Offset;
    status = ZwReadFile(File, NULL, NULL, NULL, &iosb, Data, Size, &position, NULL);
    if (NT_SUCCESS(status) && iosb.Information != Size)
        status = STATUS_END_OF_FILE;
    return status;
}

static NTSTATUS
SendSegmentedFile(WLFW_CONTEXT *w, PCWSTR Path, USHORT Message, UCHAR Type)
{
    HANDLE file;
    ULONG size, offset = 0, segment = 0;
    NTSTATUS status = OpenAsset(Path, WlfwBdfLimit, &file, &size);

    if (!NT_SUCCESS(status))
        return status;
    while (offset < size) {
        ULONG count = min((ULONG)WlfwChunk, size - offset);
        if (PeachMhiStopped(w->Device)) {
            status = STATUS_CANCELLED;
            break;
        }
        status = ReadAsset(file, offset, w->Chunk + 2, count);
        if (!NT_SUCCESS(status))
            break;
        if (!offset && Message == WlfwBdf && Type == BdfElf &&
            (count < 4 || RtlCompareMemory(w->Chunk + 2, "\x7f""ELF", 4) != 4)) {
            status = STATUS_INVALID_IMAGE_FORMAT;
            break;
        }
        Put16(w->Chunk, (USHORT)count);
        if (Message == WlfwQdssConfig) {
            DwordTlv(w, 0x10, size - offset);
            DwordTlv(w, 0x11, segment);
            AddTlv(w, 0x12, w->Chunk, (USHORT)(count + 2));
            ByteTlv(w, 0x13, (UCHAR)(offset + count == size));
        } else {
            ByteTlv(w, 1, 1);
            DwordTlv(w, 0x10, Type == BdfRegdb ? w->TargetBoard : w->Board);
            DwordTlv(w, 0x11, size - offset);
            DwordTlv(w, 0x12, segment);
            ByteTlv(w, 0x14, (UCHAR)(offset + count == size));
            ByteTlv(w, 0x15, Type);
            AddTlv(w, 0x13, w->Chunk, (USHORT)(count + 2));
        }
        status = Request(w, Message);
        if (Message == WlfwBdf && Type == BdfElf) {
            ULONG responseBytes;
            const UCHAR *flags = FindTlv(w->Reply, w->ResponseSize, 0x10, &responseBytes);
            Dword(w, L"QmiBoardResult", w->LastResult);
            Dword(w, L"QmiBoardError", w->LastError);
            if (NT_SUCCESS(status) && flags && responseBytes == sizeof(ULONGLONG)) {
                Save(w, L"QmiHostBdfData", REG_QWORD, flags, responseBytes);
                Dword(w, L"QmiHostBdfDataPresent", 1);
            }
        }

        if (!NT_SUCCESS(status))
            break;
        ++segment;
        offset += count;
    }
    Dword(w, Message == WlfwQdssConfig ? L"QmiQdssBytesAccepted" :
             Type == BdfElf ? L"QmiBoardBytesAccepted" : L"QmiRegdbBytesAccepted", offset);
    ZwClose(file);
    return status;
}

static NTSTATUS
SendDmaFile(WLFW_CONTEXT *w, PCWSTR Path, PCWSTR AlternatePath, USHORT Id, PEACH_DMA *Dma,
            BOOLEAN Optional, BOOLEAN *Published, PCWSTR ReportStatus)
{
    HANDLE file;
    ULONG size;
    ULONGLONG address;
    ULONG *savedBytes = Id == WlfwM3 ? &w->M3Bytes : Id == WlfwTme ? &w->TmeBytes :
                        Id == WlfwSoftSku ? &w->SoftSkuBytes : &w->AuxBytes;
    NTSTATUS status;

    if (w->SecondBoot) {
        size = *savedBytes;
        if (!size)
            return Optional ? STATUS_SUCCESS : STATUS_DEVICE_CONFIGURATION_ERROR;
        if (!*Published || !Dma->Va || size > Dma->Size)
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        goto publish;
    }
    status = OpenAsset(Path, WlfwAssetLimit, &file, &size);

    if (AlternatePath && (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_NO_SUCH_FILE)) {
        Path = AlternatePath;
        status = OpenAsset(Path, WlfwAssetLimit, &file, &size);
    }
    if (!NT_SUCCESS(status)) {
        Dword(w, ReportStatus, (ULONG)status);
        if (Optional && (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_NO_SUCH_FILE))
            return STATUS_SUCCESS;
        return status;
    }
    status = PeachMhiStopped(w->Device) ? STATUS_CANCELLED :
             PeachAllocateDma(w->Device, Dma, (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1));
    if (NT_SUCCESS(status))
        status = ReadAsset(file, 0, Dma->Va, size);
    ZwClose(file);
    if (NT_SUCCESS(status)) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, Path);
        Save(w, Id == WlfwM3 ? L"QmiM3Path" : Id == WlfwTme ? L"QmiTmePath" :
             Id == WlfwSoftSku ? L"W5SoftSkuLoadedPath" : L"QmiAuxPath",
             REG_SZ, Path, name.Length + sizeof(WCHAR));
        *savedBytes = size;
    }
    if (NT_SUCCESS(status)) {
publish:
        address = Dma->Logical.QuadPart;
        if (Id == WlfwTme)
            DwordTlv(w, 1, 0); // TME-L patch file, not a fuse command.
        AddTlv(w, Id == WlfwTme ? 2 : 1, &address, sizeof(address));
        DwordTlv(w, Id == WlfwTme ? 3 : 2, size);
        KeMemoryBarrier();
        *Published = TRUE;
        status = Request(w, Id);
    }
    Dword(w, ReportStatus, (ULONG)status);
    return status;
}

static NTSTATUS
ConfigureAntenna(WLFW_CONTEXT *w)
{
    NTSTATUS status;
    if (w->AntennaSwitch) {
        ULONG bytes;
        const UCHAR *antenna;
        Phase(w, L"wlfw-antenna-switch");
        status = Request(w, WlfwAntennaSwitch);
        Dword(w, L"QmiAntennaSwitchStatus", (ULONG)status);
        Dword(w, L"QmiAntennaSwitchResult", w->LastResult);
        Dword(w, L"QmiAntennaSwitchError", w->LastError);
        if (!NT_SUCCESS(status))
            return status;
        antenna = FindTlv(w->Reply, w->ResponseSize, 0x10, &bytes);
        if (antenna && bytes == sizeof(ULONGLONG)) {
            Save(w, L"QmiAntennaReported", REG_QWORD, antenna, bytes);
            Dword(w, L"QmiAntennaReportedPresent", 1);
        }
    }
    if (w->AntennaGrant) {
        const ULONGLONG grant = w->AntennaGrant;
        Phase(w, L"wlfw-antenna-grant");
        AddTlv(w, 0x10, &grant, sizeof(grant));
        status = Request(w, WlfwAntennaGrant);
        Dword(w, L"QmiAntennaGrantStatus", (ULONG)status);
        Dword(w, L"QmiAntennaGrantResult", w->LastResult);
        Dword(w, L"QmiAntennaGrantError", w->LastError);
        return status;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
StartWlan(WLFW_CONTEXT *w)
{
    enum { In = 1, Out, InOut, Host, NoInterrupt = 8 };
    // WCN7850 target tables used by the Peach v2 ath12k profile.
    static const ULONG pipes[][5] = {
        {0, Out, 32, 2048, 0}, {1, In, 32, 2048, 0}, {2, In, 32, 2048, 0},
        {3, Out, 32, 2048, 0}, {4, Out, 256, 256, NoInterrupt},
        {5, In, 32, 2048, 0}, {6, InOut, 32, 16384, 0},
        {7, Host, 0, 0, NoInterrupt}, {8, InOut, 32, 16384, 0}
    };
    static const ULONG services[][3] = {
        {0x104, Out, 3}, {0x104, In, 2}, {0x102, Out, 3}, {0x102, In, 2},
        {0x101, Out, 3}, {0x101, In, 2}, {0x103, Out, 3}, {0x103, In, 2},
        {0x100, Out, 3}, {0x100, In, 2}, {0x001, Out, 0}, {0x001, In, 2},
        {0x300, Out, 4}, {0x300, In, 1}, {0, 0, 0}
    };
    ULONG shadow[PEACH_CE_SHADOW_COUNT];
    ULONG count;
    NTSTATUS status;

    Phase(w, L"wlfw-wlan-ini");
    ByteTlv(w, 0x10, 1);
    status = Request(w, WlfwWlanIni);
    if (!NT_SUCCESS(status))
        return status;

    Phase(w, L"wlfw-wlan-cfg");
    AddTlv(w, 0x10, "WIN", 3);
    w->Chunk[0] = RTL_NUMBER_OF(pipes);
    RtlCopyMemory(w->Chunk + 1, pipes, sizeof(pipes));
    AddTlv(w, 0x11, w->Chunk, 1 + sizeof(pipes));
    w->Chunk[0] = RTL_NUMBER_OF(services);
    RtlCopyMemory(w->Chunk + 1, services, sizeof(services));
    AddTlv(w, 0x12, w->Chunk, 1 + sizeof(services));
    count = PeachCeShadowConfig(shadow);
    if (count != RTL_NUMBER_OF(shadow))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    w->Chunk[0] = (UCHAR)count;
    RtlCopyMemory(w->Chunk + 1, shadow, sizeof(shadow));
    AddTlv(w, 0x17, w->Chunk, 1 + sizeof(shadow));
    status = Request(w, WlfwWlanCfg);
    if (!NT_SUCCESS(status))
        return status;

    Phase(w, L"wlfw-wlan-mode-on");
    DwordTlv(w, 0x01, 0); // Mission mode.
    ByteTlv(w, 0x10, 0);  // Hardware debug disabled.
    status = Request(w, WlfwWlanMode);
    if (!NT_SUCCESS(status))
        return status;
    Phase(w, L"wlfw-wlan-on");
    return STATUS_SUCCESS;
}

static NTSTATUS
BootWlfw(WLFW_CONTEXT *w)
{
    static const WCHAR hex[] = L"0123456789abcdef";
    WCHAR path[] = L"\\??\\C:\\peach-stage1\\fw\\bdwlan00.e00";
    ULONG chars = RTL_NUMBER_OF(path) - 1;
    ULONG bytes;
    const UCHAR *tlv;
    ULONGLONG deadline = Until(w, StageMs);
    NTSTATUS status;

    Phase(w, L"qrtr-discovery");
    while (!w->Server || !w->Hello) {
        status = Pump(w, deadline);
        if (!NT_SUCCESS(status))
            return status;
    }
    Dword(w, L"QmiServerPort", w->Server);
    Dword(w, L"QmiServerInstance", w->Instance);

    Phase(w, L"wlfw-ind-register");
    ByteTlv(w, 0x10, 1);
    DwordTlv(w, 0x15, 0x4b4e454c);
    ByteTlv(w, 0x16, 1);
    ByteTlv(w, 0x17, 1);
    ByteTlv(w, 0x18, 1);
    if (w->CalIndications)
        ByteTlv(w, 0x1b, 1);
    status = Request(w, WlfwIndRegister);
    if (!NT_SUCCESS(status))
        return status;
    tlv = FindTlv(w->Reply, w->ResponseSize, 0x10, &bytes);
    if (tlv && bytes == sizeof(ULONGLONG)) {
        Save(w, L"QmiRegistrationFwStatus", REG_QWORD, tlv, bytes);
        Dword(w, L"QmiRegistrationFwStatusPresent", TRUE);
    }

    Phase(w, L"wlfw-host-cap");
    DwordTlv(w, 0x10, 1);
    ByteTlv(w, 0x14, 1); // BDF download through QMI.
    ByteTlv(w, 0x16, 1); // WLFW M3 information protocol.
    ByteTlv(w, 0x1a, w->SecondBoot ? 1 : 0);
    Dword(w, L"QmiHostCalDone", w->SecondBoot);
    ByteTlv(w, 0x1c, 0); // Default dynamic memory mode.
    {
        const ULONGLONG features = (1ULL << 6) | (w->HostCapAux ? (1ULL << 2) : 0);
        // Keep the existing bit 6. CNSS2 defines AUX support as bit 2.
        AddTlv(w, 0x27, &features, sizeof(features));
    }
    if (w->HostCapMlo) { // owner 0.16.0.6: as cnss2 cnss_wlfw_host_cap_parse_mlo for KIWI/MANGO/PEACH
        static const UCHAR chips[3 * 6] = { 0, 2, 0, 1, 1, 1 }; // chip 0, 2 local links, hw_link_id 0/1, both valid
        const USHORT peers = 32;
        ByteTlv(w, 0x21, 1);    // mlo_capable
        ByteTlv(w, 0x22, 0);    // mlo_chip_id
        ByteTlv(w, 0x23, 0);    // mlo_group_id
        AddTlv(w, 0x24, &peers, sizeof(peers)); // max_mlo_peer
        ByteTlv(w, 0x25, 1);    // mlo_num_chips
        AddTlv(w, 0x26, chips, sizeof(chips)); // mlo_chip_info[3]
    }
    status = Request(w, WlfwHostCap);
    Dword(w, L"QmiHostCapResult", w->LastResult);
    Dword(w, L"QmiHostCapError", w->LastError);
    if (!NT_SUCCESS(status))
        return status;

    Phase(w, L"wlfw-wait-memory-request");
    status = WaitMemoryRequest(w);
    if (!NT_SUCCESS(status))
        return status;
    if (w->SecondBoot && !w->MemRequested)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    if (w->MemRequested) {
        status = w->SecondBoot ? RespondRetainedMemory(w) : RespondMemory(w);
        if (w->SecondBoot)
            Dword(w, L"QmiSecondMemStatus", (ULONG)status);
        if (!NT_SUCCESS(status))
            return status;
    }
    Phase(w, L"wlfw-wait-memory-ready");
    deadline = Until(w, StageMs);
    while (!w->MemReady) {
        status = Pump(w, deadline);
        if (!NT_SUCCESS(status))
            return status;
    }

    Phase(w, L"wlfw-target-cap");
    status = ReadCaps(w);
    if (!NT_SUCCESS(status))
        return status;

    Phase(w, L"wlfw-tme");
    status = SendDmaFile(w, L"\\??\\C:\\peach-stage1\\fw\\tmel_peach_20.elf",
                         L"\\??\\C:\\peach-stage1\\fw\\tmel.bin", WlfwTme, &w->Tme, TRUE,
                         &w->TmePublished, L"QmiTmeStatus");
    if (w->TmePublished && w->PendingId == WlfwTme && w->Response) {
        Dword(w, L"QmiTmeResult", w->LastResult);
        Dword(w, L"QmiTmeError", w->LastError);
        if (w->TmeContinue53 && status == STATUS_DEVICE_PROTOCOL_ERROR && w->LastResult == 1 &&
            w->LastError == TmeHardwareRestricted) {
            w->TmeOutcome = TmeRestrictedContinued;
            status = STATUS_SUCCESS;
        }
    }
    if (w->TmeOutcome != TmeRestrictedContinued)
        w->TmeOutcome = !NT_SUCCESS(status) ? TmeRejected : w->TmePublished ? TmeAccepted : TmeMissing;
    if (!NT_SUCCESS(status))
        return status;
    if (w->SoftSku && w->HasSoftSkuPath) {
        // cnss2.ko cnss_driver_event_work (0xbe9c..0xbea8): WLFW_SOFT_SKU_INFO_REQ (0x60) after TME.
        Phase(w, L"wlfw-softsku");
        status = SendDmaFile(w, w->SoftSkuPathBuf, NULL,
                             WlfwSoftSku, &w->SoftSkuDma, TRUE, &w->SoftSkuPublished, L"W5SoftSkuStatus");
        if (!NT_SUCCESS(status))
            return status;
    }
    Phase(w, L"wlfw-regdb");
    status = SendSegmentedFile(w, L"\\??\\C:\\peach-stage1\\fw\\regdb.bin", WlfwBdf, BdfRegdb);
    if (!NT_SUCCESS(status))
        return status;

    if (w->BdfElf) {
        // cnss2.ko cnss_wlfw_bdf_dnld_send_sync (0x25760..0x258ec): nubia_get_hw_id() != 6 selects bdwlan.elf.
        static const WCHAR elfPath[] = L"\\??\\C:\\peach-stage1\\fw\\bdwlan.elf";
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, elfPath);
        Save(w, L"QmiBoardPath", REG_SZ, elfPath, name.Length + sizeof(WCHAR));
        Phase(w, L"wlfw-board");
        status = SendSegmentedFile(w, elfPath, WlfwBdf, BdfElf);
    } else {
        path[chars - 2] = hex[(w->BoardAsset >> 4) & 15];
        path[chars - 1] = hex[w->BoardAsset & 15];
        if (w->BoardAsset <= 0xff) {
            RtlMoveMemory(path + chars - 6, path + chars - 4, 5 * sizeof(WCHAR));
        } else {
            path[chars - 6] = hex[(w->BoardAsset >> 12) & 15];
            path[chars - 5] = hex[(w->BoardAsset >> 8) & 15];
        }
        {
            UNICODE_STRING name;
            RtlInitUnicodeString(&name, path);
            Save(w, L"QmiBoardPath", REG_SZ, path, name.Length + sizeof(WCHAR));
        }
        Phase(w, L"wlfw-board");
        status = SendSegmentedFile(w, path, WlfwBdf, BdfElf);
    }
    if (!NT_SUCCESS(status))
        return status;
    Phase(w, L"wlfw-m3");
    status = SendDmaFile(w, L"\\??\\C:\\peach-stage1\\fw\\phy_ucode20.elf",
                         L"\\??\\C:\\peach-stage1\\fw\\m3.bin", WlfwM3, &w->M3, TRUE,
                         &w->M3Published, L"QmiM3Status");
    if (!NT_SUCCESS(status))
        return status;
    if (w->Capabilities & (1ULL << 2)) {
        Phase(w, L"wlfw-aux");
        status = SendDmaFile(w, L"\\??\\C:\\peach-stage1\\fw\\aux_ucode20.elf", NULL, WlfwAux, &w->Aux, FALSE,
                             &w->AuxPublished, L"QmiAuxStatus");
        if (!NT_SUCCESS(status))
            return status;
    }
    if (w->QdssConfig) {
        Phase(w, L"wlfw-qdss-config");
        status = SendSegmentedFile(w, L"\\??\\C:\\peach-stage1\\fw\\qdss_trace_config_v2.cfg",
                                   WlfwQdssConfig, 0);
        Dword(w, L"QmiQdssStatus", (ULONG)status);
        if (!NT_SUCCESS(status))
            return status;
    }
    Phase(w, L"wlfw-wait-ready");
    w->ReadyWaitStart = (ULONG)((Clock100ns() - w->Start) / 10000);
    deadline = Until(w, w->ReadyWaitMs);
    while (!w->InitDone && (!w->FwReady || w->Device->Mode >= PeachWmi)) {
        status = Pump(w, deadline);
        if (!NT_SUCCESS(status))
            return status;
    }
    Phase(w, L"wlfw-ready");
    return STATUS_SUCCESS;
}

// owner 0.17.0.1: cnss2 cnss_fw_ready_hdlr in CNSS_IN_COLD_BOOT_CAL sends WLAN_MODE CALIBRATION (7) and waits for
// WLFW_CAL_DONE_IND; then WLAN_MODE OFF and a device power cycle. Here (no power cycle):
// 1 = CAL, wait, OFF, then mission; 2 = CAL, wait, mission (no OFF); 3 = CAL, wait, stop (no mission).
static NTSTATUS
ColdBootCal(WLFW_CONTEXT *w)
{
    ULONGLONG start = Clock100ns(), deadline;
    NTSTATUS status;

    w->CalDoneCount = 0;
    Phase(w, L"wlfw-cal-mode");
    DwordTlv(w, 0x01, 7);
    ByteTlv(w, 0x10, 0);
    status = Request(w, WlfwWlanMode);
    Dword(w, L"QmiCalModeStatus", (ULONG)status);
    Dword(w, L"QmiCalModeResult", w->LastResult);
    Dword(w, L"QmiCalModeError", w->LastError);
    if (!NT_SUCCESS(status))
        return status;
    Phase(w, L"wlfw-cal-wait");
    deadline = Until(w, 20000);
    while (!w->CalDoneCount) {
        status = Pump(w, deadline);
        if (!NT_SUCCESS(status))
            break;
    }
    w->CalWaitMs = (ULONG)((Clock100ns() - start) / 10000);
    Dword(w, L"QmiCalWaitMs", w->CalWaitMs);
    Dword(w, L"QmiCalDoneCount", w->CalDoneCount);
    Dword(w, L"QmiCalWaitStatus", (ULONG)status);
    if (!w->CalDoneCount)
        return status;
    if (w->ColdBootCal == 3)
        return STATUS_CANCELLED;
    if (w->ColdBootCal == 1 || w->ColdBootCal == 4) {
        Phase(w, L"wlfw-cal-off");
        DwordTlv(w, 0x01, 4);
        ByteTlv(w, 0x10, 0);
        status = Request(w, WlfwWlanMode);
        Dword(w, L"QmiCalOffStatus", (ULONG)status);
        Dword(w, L"QmiCalOffResult", w->LastResult);
        Dword(w, L"QmiCalOffError", w->LastError);
        if (!NT_SUCCESS(status))
            return status;
    }
    Phase(w, L"wlfw-cal-done");
    return STATUS_SUCCESS;
}

static NTSTATUS
RestartCalibrated(WLFW_CONTEXT *w)
{
    ULONG waitMs;
    NTSTATUS status;

    if (!w->MemoryPublished || !w->MemCount || !w->CalDoneCount)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    w->FirstCount = w->MemCount;
    w->FirstMemBytes = w->MemBytes;
    RtlCopyMemory(w->FirstRequests, w->Requests, w->MemCount * sizeof(*w->Requests));
    Save(w, L"QmiCalFirstMemPlan", REG_BINARY, w->FirstRequests, w->FirstCount * sizeof(*w->FirstRequests));
    Dword(w, L"QmiCalFirstMemCount", w->FirstCount);
    Dword(w, L"QmiSecondMessageStart", w->LogCount);
    Phase(w, L"wlfw-cal-restart");
    FlushedDword(w, L"QmiRestartBhiStatus", (ULONG)STATUS_PENDING);
    status = PeachBhiRestart(w->Device, w->RestartMethod | (w->RestartPrep << 8), &waitMs); // owner 0.18.0.5
    Dword(w, L"QmiRestartPblWaitMs", waitMs);
    FlushedDword(w, L"QmiRestartBhiStatus", (ULONG)status);
    if (!NT_SUCCESS(status))
        return status;
    FlushedDword(w, L"QmiRestartMhiStatus", (ULONG)STATUS_PENDING);
    status = PeachMhiRestartTransport(w->Device);
    FlushedDword(w, L"QmiRestartMhiStatus", (ULONG)status);
    if (!NT_SUCCESS(status))
        return status;

    w->SecondBoot = TRUE;
    w->Budget = Clock100ns() + RunMs * 10000ULL;
    w->Server = w->Instance = w->MemAttempt = 0;
    w->RequestSize = w->ResponseSize = w->TlvBytes = 0;
    w->Hello = w->MemRequested = w->MemReady = w->InitDone = w->FwReady = w->Response = FALSE;
    w->MemoryDelayed = w->AllowDelayedError = FALSE;
    w->Capabilities = 0;
    w->Device->CmemBase = w->Device->CmemSize = 0;
    FlushedDword(w, L"QmiRestartWlfwStatus", (ULONG)STATUS_PENDING);
    status = BootWlfw(w);
    FlushedDword(w, L"QmiRestartWlfwStatus", (ULONG)status);
    return status;
}

static WLFW_CONTEXT *LabWlfw; // lab only: the message channel while the link runs (same thread)

// lab only: asks the chip's firmware for its own memory or registers (WLFW message 0x30, what Android's athdiag uses)
NTSTATUS
PeachWlfwLabRead(ULONG Address, ULONG Type, ULONG Bytes, ULONG Piece, UCHAR *Out, ULONG *Done)
{
    WLFW_CONTEXT *w = LabWlfw;
    NTSTATUS status = STATUS_SUCCESS;
    const UCHAR *p;
    ULONG n, size;

    *Done = 0;
    if (!w)
        return STATUS_DEVICE_NOT_READY;
    if (!Piece || Piece > WlfwChunk)
        Piece = 2048;
    w->Budget = Clock100ns() + 40000 * 10000ULL;
    while (*Done < Bytes) {
        n = min(Bytes - *Done, Piece);
        w->LogCount = 0;
        w->TlvBytes = 0;
        DwordTlv(w, 0x01, Address + *Done);
        DwordTlv(w, 0x02, Type);
        DwordTlv(w, 0x03, n);
        status = Request(w, 0x30);
        if (!NT_SUCCESS(status))
            break;
        p = FindTlv(w->Reply, w->ResponseSize, 0x10, &size);
        if (!p || size < 2 || (ULONG)Get16(p) > size - 2 || !Get16(p)) {
            status = STATUS_DEVICE_PROTOCOL_ERROR;
            break;
        }
        n = min(n, (ULONG)Get16(p));
        RtlCopyMemory(Out + *Done, p + 2, n);
        *Done += n;
    }
    Dword(w, L"WlanLabFwResult", w->LastResult);
    Dword(w, L"WlanLabFwError", w->LastError);
    return status;
}

NTSTATUS
PeachWlfwRun(PEACH_DEVICE *p, WDFKEY Key)
{
    WLFW_CONTEXT *w = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*w), 'flWN');
    LARGE_INTEGER time;
    NTSTATUS status;

    if (!w)
        return STATUS_INSUFFICIENT_RESOURCES;
    w->Device = p;
    w->Key = Key;
    w->Board = MAXULONG;
    p->CmemBase = 0;
    p->CmemSize = 0;
    w->Start = Clock100ns();
    w->Budget = w->Start + RunMs * 10000ULL;
    KeQuerySystemTimePrecise(&time);
    Save(w, L"QmiReportTime", REG_QWORD, &time, sizeof(time));
    Dword(w, L"QmiSchema", 7);
    Dword(w, L"WmiSchema", 0);
    Dword(w, L"ScanSchema", 0);
    Dword(w, L"QmiServerPort", 0);
    Dword(w, L"QmiServerInstance", 0);
    Dword(w, L"QmiRegistrationFwStatusPresent", FALSE);
    Dword(w, L"QmiBoardId", MAXULONG);
    Dword(w, L"QmiTargetBoardId", MAXULONG);
    Dword(w, L"QmiBoardAssetId", MAXULONG);
    Dword(w, L"QmiHostBdfDataPresent", 0);
    Dword(w, L"QmiAntennaReportedPresent", 0);
    Dword(w, L"QmiBoardResult", MAXULONG);
    Dword(w, L"QmiBoardError", MAXULONG);
    Dword(w, L"QmiHostCapResult", MAXULONG);
    Dword(w, L"QmiHostCapError", MAXULONG);
    Dword(w, L"QmiAntennaSwitchStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiAntennaGrantStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiAntennaSwitchResult", MAXULONG);
    Dword(w, L"QmiAntennaSwitchError", MAXULONG);
    Dword(w, L"QmiAntennaGrantResult", MAXULONG);
    Dword(w, L"QmiAntennaGrantError", MAXULONG);
    Dword(w, L"QmiCmemBase", 0);
    Dword(w, L"QmiCmemSize", 0);
    Dword(w, L"QmiOlCprBytes", 0);
    Text(w, L"QmiFwTimestamp", (const UCHAR *)"", 0);
    Text(w, L"QmiFwBuildId", (const UCHAR *)"", 0);
    Text(w, L"QmiBoardPath", (const UCHAR *)"", 0);
    Text(w, L"QmiM3Path", (const UCHAR *)"", 0);
    Text(w, L"QmiAuxPath", (const UCHAR *)"", 0);
    Text(w, L"QmiTmePath", (const UCHAR *)"", 0);
    Text(w, L"W5SoftSkuLoadedPath", (const UCHAR *)"", 0);
    Dword(w, L"QmiRegdbBytesAccepted", 0);
    Dword(w, L"QmiBoardBytesAccepted", 0);
    Dword(w, L"QmiQdssBytesAccepted", 0);
    Dword(w, L"QmiQdssStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"W5SoftSkuStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiQrtrHello", 0);
    Dword(w, L"QmiMemoryBytes", 0);
    Dword(w, L"QmiMemAttempts", 0);
    Dword(w, L"QmiMemoryDelayed", FALSE);
    Dword(w, L"QmiTmeStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiTmeResult", MAXULONG);
    Dword(w, L"QmiTmeError", MAXULONG);
    Dword(w, L"QmiM3Status", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiAuxStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiNtStatus", (ULONG)STATUS_PENDING);
    Dword(w, L"QmiCalReused", 0);
    Dword(w, L"QmiSecondMissionStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiSecondWmiStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiHostCalDone", 0);
    Dword(w, L"QmiSecondMessageStart", MAXULONG);
    Dword(w, L"QmiRestartPblWaitMs", 0);
    Dword(w, L"QmiRestartBhiStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiRestartMhiStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiRestartWlfwStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiSecondMemCount", 0);
    Dword(w, L"QmiSecondMemStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(w, L"QmiCalFirstMemCount", 0);
    Phase(w, L"wlfw-memory-options");
    status = MemoryOptions(w);
    if (NT_SUCCESS(status))
        status = BootWlfw(w);
    if (NT_SUCCESS(status) && p->Mode >= PeachWmi)
        status = ConfigureAntenna(w);
    if (NT_SUCCESS(status) && p->Mode >= PeachWmi && w->ColdBootCal) // owner 0.17.0.1
        status = ColdBootCal(w);
    if (NT_SUCCESS(status) && w->ColdBootCal == 4) {
        status = RestartCalibrated(w);
        if (NT_SUCCESS(status))
            status = ConfigureAntenna(w);
    }
    if (NT_SUCCESS(status) && p->Mode >= PeachWmi) {
        status = StartWlan(w);
        if (w->SecondBoot)
            Dword(w, L"QmiSecondMissionStatus", (ULONG)status);
    }
    Dword(w, L"QmiNtStatus", (ULONG)status);
    Dword(w, L"QmiElapsedMs", (ULONG)((Clock100ns() - w->Start) / 10000));
    Dword(w, L"QmiMessageCount", w->LogCount);
    Dword(w, L"QmiQrtrRx", w->QrtrRx);
    Dword(w, L"QmiQrtrTx", w->QrtrTx);
    Dword(w, L"QmiLastControl", w->LastControl);
    Dword(w, L"QmiInitDone", w->InitDone);
    Dword(w, L"QmiFwReady", w->FwReady);
    Dword(w, L"QmiTmeOutcome", w->TmeOutcome);
    Dword(w, L"QmiLastIndication", w->LastIndication);
    Dword(w, L"QmiIndications", w->Indications);
    Dword(w, L"QmiLastCalIndication", w->LastCalIndication);
    Dword(w, L"QmiLastQdssIndication", w->LastQdssIndication);
    Dword(w, L"QmiReadyWaitStartMs", w->ReadyWaitStart);
    Dword(w, L"QmiMemoryCount", w->MemCount);
    Dword(w, L"QmiMemoryBytes", w->MemBytes);
    Dword(w, L"QmiMemoryPublished", w->MemoryPublished);
    Dword(w, L"QmiDmaPinned", w->MemoryPublished || w->M3Published || w->AuxPublished || w->TmePublished || w->SoftSkuPublished);
    if (w->LogCount)
        Save(w, L"QmiMessages", REG_BINARY, w->Log, w->LogCount * sizeof(*w->Log));
    if (w->MemCount)
        Save(w, L"QmiMemory", REG_BINARY, w->Requests, w->MemCount * sizeof(*w->Requests));
    if (!w->MemoryPublished)
        FreeUnpublishedMemory(w);
    if (!w->M3Published)
        PeachFreeDma(p, &w->M3);
    if (!w->AuxPublished)
        PeachFreeDma(p, &w->Aux);
    if (!w->TmePublished)
        PeachFreeDma(p, &w->Tme);
    if (!w->SoftSkuPublished)
        PeachFreeDma(p, &w->SoftSkuDma);
    // The existing mode 5/6 stop path pins the adapter through the next fresh PCIe boot.
    if (NT_SUCCESS(status) && p->Mode >= PeachWmi) {
        LabWlfw = w;
        status = PeachWmiBoot(p, Key);
        LabWlfw = NULL;
        if (w->SecondBoot)
            Dword(w, L"QmiSecondWmiStatus", (ULONG)status);
    }
    ExFreePoolWithTag(w, 'flWN');
    return status;
}
