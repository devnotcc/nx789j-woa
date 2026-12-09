// nxucsi: UcmUcsiCx PPM client for the NX789J USB-C port. The PPM is the ADSP (pmic_glink UCSI 1.1); the transport
// is nxbatt's GLINK channel, reached through \Callback\NxUcsi (see nxucsi_if.h). With this, Windows' inbox UCSI/UCM
// stack learns attach/detach, data role and power role, and drives the URS dual-role controller (host <-> function).
// ACPI: \_SB.UCSI (_HID NXUC0001) with child CON0 (_ADR 0, _UPC Type-C, _PLD GroupToken/Position = URS children).
// Registry out (Services\nxucsi\Parameters): Phase, Sends, Gets, Notifies, Fails, LastCci, LastCtrl.
#include <ntddk.h>
#include <wdf.h>
#include <UcmUcsi/1.0/UcmucsiCx.h>
#include "nxucsi_if.h"

typedef struct {
    UCMUCSIPPM Ppm;
    WDFQUEUE Queue;
    WDFWORKITEM NotifyWork;
    PCALLBACK_OBJECT Obj;
    PVOID Reg;
    KMUTEX Lock;
    volatile LONG Started;
    ULONG Sends, Gets, Notifies, Fails, LastCci;
    ULONGLONG LastCtrl;
    ULONG Trace[64][4];   // {op | status<<8, CONTROL lo, CONTROL hi, CCI}, ring
    ULONG TraceN;
} NXU;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXU, Ctx)

DRIVER_INITIALIZE DriverEntry;
static EVT_WDF_DRIVER_DEVICE_ADD Add;
static EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
static EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
static EVT_WDF_DEVICE_D0_ENTRY D0Entry;
static EVT_WDF_DEVICE_D0_EXIT D0Exit;
static EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL Ioctl;
static EVT_WDF_WORKITEM NotifyWork;

static void RegDword(PCWSTR Name, ULONG V)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxucsi\\Parameters", Name, REG_DWORD, &V, sizeof(V));
}
static void RegPhase(PCWSTR P)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxucsi\\Parameters", L"Phase", REG_SZ, (PVOID)P,
                          (ULONG)(wcslen(P) + 1) * sizeof(WCHAR));
}

// One round trip through nxbatt. PASSIVE_LEVEL. Serialized (nxbatt has a single request slot).
static NTSTATUS Xfer(NXU *u, ULONG Op, UCHAR *Block)
{
    NXUCSI_REQ r;
    LARGE_INTEGER t;
    NTSTATUS s = STATUS_DEVICE_NOT_READY;
    ULONG tries;
    if (u->Obj == NULL)
        return STATUS_DEVICE_NOT_READY;
    KeWaitForSingleObject(&u->Lock, Executive, KernelMode, FALSE, NULL);
    for (tries = 0; tries < 40; tries++) {   // nxbatt may be busy or not up yet: retry ~2 s
        RtlZeroMemory(&r, sizeof(r));
        r.Op = Op;
        if (Op == NXUCSI_OP_WRITE)
            RtlCopyMemory(r.Block, Block, NXUCSI_BLOCK);
        KeInitializeEvent(&r.Done, NotificationEvent, FALSE);
        ExNotifyCallback(u->Obj, NXUCSI_SUBMIT, &r);
        if (r.Accepted) {
            t.QuadPart = -30000000LL;   // 3 s
            if (KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT) {
                // nxbatt still owns r: we must not return while it can write to it. Wait without limit.
                KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, NULL);
            }
            s = r.Status;
            if (NT_SUCCESS(s) && Op == NXUCSI_OP_READ)
                RtlCopyMemory(Block, r.Block, NXUCSI_BLOCK);
            break;
        }
        t.QuadPart = -500000LL;   // 50 ms
        KeDelayExecutionThread(KernelMode, FALSE, &t);
    }
    {
        ULONG *t = u->Trace[u->TraceN++ & 63];
        t[0] = Op | ((ULONG)(s & 0xFF) << 8) | (r.Accepted ? 0x10000 : 0) | (((ULONG)(KeQueryUnbiasedInterruptTime() / 10000) & 0x7FFF) << 17);
        t[1] = *(ULONG *)(Block + 8); t[2] = *(ULONG *)(Block + 12); t[3] = *(ULONG *)(Block + 4);
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxucsi\\Parameters", L"Trace", REG_BINARY, u->Trace, sizeof(u->Trace));
        RegDword(L"TraceN", u->TraceN);
    }
    if (NT_SUCCESS(s) && Op == NXUCSI_OP_READ && ((*(ULONG *)(Block + 4) >> 8) & 0xFF))
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxucsi\\Parameters", L"LastMsgIn", REG_BINARY, Block + 16, 16);
    KeReleaseMutex(&u->Lock, FALSE);
    if (!NT_SUCCESS(s))
        u->Fails++;
    return s;
}

// nxbatt -> us: ADSP raised UC_UCSI_USBC_NOTIFY_IND. Called on nxbatt's thread: never block here.
static VOID BridgeCb(PVOID Context, PVOID A1, PVOID A2)
{
    NXU *u = (NXU *)Context;
    UNREFERENCED_PARAMETER(A2);
    if (A1 == NXUCSI_NOTIFY && u->Started)
        WdfWorkItemEnqueue(u->NotifyWork);
}

static VOID NotifyWork(WDFWORKITEM W)
{
    NXU *u = Ctx(WdfWorkItemGetParentObject(W));
    UCSI_DATA_BLOCK b;
    RtlZeroMemory(&b, sizeof(b));
    if (!u->Started || !NT_SUCCESS(Xfer(u, NXUCSI_OP_READ, (UCHAR *)&b)))
        return;
    u->Notifies++;
    u->LastCci = *(ULONG *)&b.CCI;
    UcmUcsiPpmNotification(u->Ppm, &b);
}

static VOID Ioctl(WDFQUEUE Q, WDFREQUEST R, size_t OutLen, size_t InLen, ULONG Code)
{
    NXU *u = Ctx(WdfIoQueueGetDevice(Q));
    NTSTATUS s = STATUS_INVALID_DEVICE_REQUEST;
    size_t info = 0;
    UNREFERENCED_PARAMETER(OutLen);
    UNREFERENCED_PARAMETER(InLen);
    if (Code == IOCTL_UCMUCSI_PPM_SEND_UCSI_DATA_BLOCK) {
        PUCMUCSI_PPM_SEND_UCSI_DATA_BLOCK_IN_PARAMS in;
        s = WdfRequestRetrieveInputBuffer(R, sizeof(*in), (PVOID *)&in, NULL);
        if (NT_SUCCESS(s)) {
            u->Sends++;
            u->LastCtrl = *(ULONGLONG *)&in->UcmUcsiDataBlock.Control;
            s = Xfer(u, NXUCSI_OP_WRITE, (UCHAR *)&in->UcmUcsiDataBlock);
            // The ADSP PPM needs seconds for PPM_RESET (Linux allows 10 s); UcmUcsiCx polls ~1 s. Hold the
            // request until CCI.ResetCompleted (bit 27) so the class extension sees a finished reset.
            if (NT_SUCCESS(s) && (u->LastCtrl & 0xFF) == 0x01) {
                UCHAR b[NXUCSI_BLOCK];
                LARGE_INTEGER d;
                ULONG ms, cci = 0;
                d.QuadPart = -500000LL;   // 50 ms
                for (ms = 0; ms < 10000; ms += 50) {
                    if (NT_SUCCESS(Xfer(u, NXUCSI_OP_READ, b))) {
                        cci = *(ULONG *)(b + 4);
                        if (cci & 0x08000000)
                            break;
                    }
                    KeDelayExecutionThread(KernelMode, FALSE, &d);
                }
                RegDword(L"ResetMs", ms);
                RegDword(L"ResetCci", cci);
            }
        }
    } else if (Code == IOCTL_UCMUCSI_PPM_GET_UCSI_DATA_BLOCK) {
        PUCMUCSI_PPM_GET_UCSI_DATA_BLOCK_OUT_PARAMS out;
        s = WdfRequestRetrieveOutputBuffer(R, sizeof(*out), (PVOID *)&out, NULL);
        if (NT_SUCCESS(s)) {
            u->Gets++;
            s = Xfer(u, NXUCSI_OP_READ, (UCHAR *)&out->UcmUcsiDataBlock);
            if (NT_SUCCESS(s))
                info = sizeof(*out);
        }
    }
    WdfRequestCompleteWithInformation(R, s, info);
    if (((u->Sends + u->Gets) & 15) == 1) {
        RegDword(L"Sends", u->Sends); RegDword(L"Gets", u->Gets); RegDword(L"Notifies", u->Notifies);
        RegDword(L"Fails", u->Fails); RegDword(L"LastCci", u->LastCci); RegDword(L"LastCtrlLo", (ULONG)u->LastCtrl);
    }
}

static NTSTATUS Prepare(WDFDEVICE D, WDFCMRESLIST Raw, WDFCMRESLIST Trans)
{
    NXU *u = Ctx(D);
    UCMUCSI_CONNECTOR_COLLECTION coll;
    UCMUCSI_CONNECTOR_INFO ci;
    UCMUCSI_PPM_CONFIG pc;
    WDF_IO_QUEUE_CONFIG qc;
    WDF_OBJECT_ATTRIBUTES a;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Raw);
    UNREFERENCED_PARAMETER(Trans);
    if (u->Ppm)
        return STATUS_SUCCESS;
    s = UcmUcsiConnectorCollectionCreate(D, WDF_NO_OBJECT_ATTRIBUTES, &coll);
    if (!NT_SUCCESS(s)) { RegPhase(L"collection-create failed"); RegDword(L"Status", s); return s; }
    UCMUCSI_CONNECTOR_INFO_INIT(&ci);
    ci.ConnectorId = 0;   // = _ADR of \_SB.UCSI.CON0
    s = UcmUcsiConnectorCollectionAddConnector(coll, &ci);
    if (!NT_SUCCESS(s)) { RegPhase(L"add-connector failed"); RegDword(L"Status", s); return s; }
    UCMUCSI_PPM_CONFIG_INIT(&pc, coll);
    pc.UsbDeviceControllerEnabled = TRUE;
    s = UcmUcsiPpmCreate(D, &pc, WDF_NO_OBJECT_ATTRIBUTES, &u->Ppm);
    if (!NT_SUCCESS(s)) { RegPhase(L"ppm-create failed"); RegDword(L"Status", s); return s; }
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchSequential);
    qc.EvtIoDeviceControl = Ioctl;
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ExecutionLevel = WdfExecutionLevelPassive;
    s = WdfIoQueueCreate(D, &qc, &a, &u->Queue);
    if (!NT_SUCCESS(s)) { RegPhase(L"queue-create failed"); RegDword(L"Status", s); return s; }
    UcmUcsiPpmSetUcsiCommandRequestQueue(u->Ppm, u->Queue);
    RegPhase(L"prepared");
    return STATUS_SUCCESS;
}

static NTSTATUS Release(WDFDEVICE D, WDFCMRESLIST Trans)
{
    UNREFERENCED_PARAMETER(D);
    UNREFERENCED_PARAMETER(Trans);
    return STATUS_SUCCESS;
}

static NTSTATUS D0Entry(WDFDEVICE D, WDF_POWER_DEVICE_STATE Prev)
{
    NXU *u = Ctx(D);
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Prev);
    InterlockedExchange(&u->Started, 1);
    s = UcmUcsiPpmStart(u->Ppm);
    RegDword(L"PpmStart", (ULONG)s);
    RegPhase(NT_SUCCESS(s) ? L"ppm started" : L"ppm start failed");
    if (!NT_SUCCESS(s))
        InterlockedExchange(&u->Started, 0);
    return s;
}

static NTSTATUS D0Exit(WDFDEVICE D, WDF_POWER_DEVICE_STATE Target)
{
    NXU *u = Ctx(D);
    UNREFERENCED_PARAMETER(Target);
    InterlockedExchange(&u->Started, 0);
    UcmUcsiPpmStop(u->Ppm);
    return STATUS_SUCCESS;
}

static VOID Cleanup(WDFOBJECT O)
{
    NXU *u = Ctx(O);
    if (u->Reg) { ExUnregisterCallback(u->Reg); u->Reg = NULL; }
    if (u->Obj) { ObDereferenceObject(u->Obj); u->Obj = NULL; }
}

static NTSTATUS Add(WDFDRIVER Drv, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES a;
    WDF_WORKITEM_CONFIG wc;
    UCMUCSI_DEVICE_CONFIG dc;
    WDFDEVICE d;
    NXU *u;
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Drv);

    s = UcmUcsiDeviceInitInitialize(Init);
    if (!NT_SUCCESS(s)) { RegPhase(L"devinit failed"); RegDword(L"Status", s); return s; }
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = Prepare;
    pnp.EvtDeviceReleaseHardware = Release;
    pnp.EvtDeviceD0Entry = D0Entry;
    pnp.EvtDeviceD0Exit = D0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, NXU);
    a.EvtCleanupCallback = Cleanup;
    s = WdfDeviceCreate(&Init, &a, &d);
    if (!NT_SUCCESS(s)) { RegPhase(L"device-create failed"); RegDword(L"Status", s); return s; }
    u = Ctx(d);
    KeInitializeMutex(&u->Lock, 0);
    UCMUCSI_DEVICE_CONFIG_INIT(&dc);
    s = UcmUcsiDeviceInitialize(d, &dc);
    if (!NT_SUCCESS(s)) { RegPhase(L"ucsi-device-init failed"); RegDword(L"Status", s); return s; }
    WDF_WORKITEM_CONFIG_INIT(&wc, NotifyWork);
    wc.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = d;
    s = WdfWorkItemCreate(&wc, &a, &u->NotifyWork);
    if (!NT_SUCCESS(s)) { RegPhase(L"workitem failed"); return s; }
    RtlInitUnicodeString(&n, NXUCSI_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    s = ExCreateCallback(&u->Obj, &oa, TRUE, TRUE);
    if (NT_SUCCESS(s))
        u->Reg = ExRegisterCallback(u->Obj, BridgeCb, u);
    RegDword(L"Bridge", u->Reg != NULL);
    RegPhase(L"added");
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT D, PUNICODE_STRING Reg)
{
    WDF_DRIVER_CONFIG c;
    WDF_DRIVER_CONFIG_INIT(&c, Add);
    return WdfDriverCreate(D, Reg, WDF_NO_OBJECT_ATTRIBUTES, &c, WDF_NO_HANDLE);
}
void *volatile NxRelocAnchor = (void *)DriverEntry;
