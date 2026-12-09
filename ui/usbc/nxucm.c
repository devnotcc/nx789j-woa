// nxucm: UcmCx connector client for the NX789J USB-C port. It is the UCSI OPM itself: it drives the ADSP PPM
// (pmic_glink UCSI 1.1, via nxbatt's \Callback\NxUcsi bridge) and reports attach/detach + partner type to UcmCx,
// which tells the URS dual-role driver to load the host (xHCI) or function (UFX) stack. (UcmUcsiCx does not
// drive URS - "role switching is handled in firmware" on UCSI systems - hence this client; see nxucsi.c.)
// ACPI \_SB.UCSI (_HID NXUC0001). Registry out (Services\nxucm\Parameters): Phase, Attached, Partner, Connected,
// StatusRaw, Polls, Kicks, CmdFails, ResetMs.
#include <ntddk.h>
#include <wdf.h>
#include <ucm/1.0/UcmCx.h>
#include "nxucsi_if.h"

typedef struct {
    UCMCONNECTOR Conn;
    PCALLBACK_OBJECT Obj;
    PVOID Reg;
    KMUTEX Lock;
    KEVENT Kick, Stop;
    PKTHREAD Thread;
    BOOLEAN Attached;
    UCM_TYPEC_PARTNER Partner;
    ULONG Polls, Kicks, CmdFails, ResetMs;
    BOOLEAN QscrOn, QscrDisabled;
    ULONG QscrWrites;
} NXM;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXM, Ctx)

DRIVER_INITIALIZE DriverEntry;
static EVT_WDF_DRIVER_DEVICE_ADD Add;
static EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
static EVT_WDF_DEVICE_D0_ENTRY D0Entry;
static EVT_WDF_DEVICE_D0_EXIT D0Exit;

static void RegDword(PCWSTR Name, ULONG V)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxucm\\Parameters", Name, REG_DWORD, &V, sizeof(V));
}
static void RegPhase(PCWSTR P)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxucm\\Parameters", L"Phase", REG_SZ, (PVOID)P,
                          (ULONG)(wcslen(P) + 1) * sizeof(WCHAR));
}
static void Sleep(ULONG Ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)Ms * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

// one round trip through nxbatt (single slot, retried while busy / not up yet)
static NTSTATUS Xfer(NXM *u, ULONG Op, UCHAR *Block)
{
    NXUCSI_REQ r;
    LARGE_INTEGER t;
    ULONG tries;
    for (tries = 0; tries < 40; tries++) {
        RtlZeroMemory(&r, sizeof(r));
        r.Op = Op;
        if (Op == NXUCSI_OP_WRITE)
            RtlCopyMemory(r.Block, Block, NXUCSI_BLOCK);
        KeInitializeEvent(&r.Done, NotificationEvent, FALSE);
        ExNotifyCallback(u->Obj, NXUCSI_SUBMIT, &r);
        if (r.Accepted) {
            t.QuadPart = -30000000LL;
            if (KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT)
                KeWaitForSingleObject(&r.Done, Executive, KernelMode, FALSE, NULL);   // r is nxbatt's until Done
            if (NT_SUCCESS(r.Status) && Op == NXUCSI_OP_READ)
                RtlCopyMemory(Block, r.Block, NXUCSI_BLOCK);
            return r.Status;
        }
        Sleep(50);
    }
    return STATUS_DEVICE_NOT_READY;
}

#define CCI_CONN(c) (((c) >> 1) & 0x7F)
#define CCI_LEN(c) (((c) >> 8) & 0xFF)
#define CCI_RESET (1u << 27)
#define CCI_BUSY (1u << 28)
#define CCI_ACK (1u << 29)
#define CCI_ERR (1u << 30)
#define CCI_DONE (1u << 31)

// ---- QSCRATCH VBUS-valid override (Linux dwc3-qcom dwc3_qcom_vbus_override_enable) ----
// Device mode needs UTMI VBUS valid / session valid and SS lane power present forced on, otherwise the controller
// runs (DCTL.RunStop) but never connects to the host. Only touched while URS is in function mode with a host attached.
#define QSCR_PHYS 0x0A6F8800ULL
#define QSCR_HS_PHY_CTRL 0x10
#define QSCR_SS_PHY_CTRL 0x30
#define HS_VBUS_BITS ((1u << 20) | (1u << 28))   // UTMI_OTG_VBUS_VALID | SW_SESSVLD_SEL
#define SS_PWR_BIT (1u << 24)                     // LANE0_PWR_PRESENT

static ULONG RegReadAbs(PCWSTR Path, PCWSTR Name, ULONG Def)
{
    UNICODE_STRING p, n;
    OBJECT_ATTRIBUTES oa;
    HANDLE k;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    ULONG len, v = Def;
    RtlInitUnicodeString(&p, Path);
    RtlInitUnicodeString(&n, Name);
    InitializeObjectAttributes(&oa, &p, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&k, KEY_READ, &oa)))
        return Def;
    if (NT_SUCCESS(ZwQueryValueKey(k, &n, KeyValuePartialInformation, buf, sizeof(buf), &len))) {
        PKEY_VALUE_PARTIAL_INFORMATION i = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
        if (i->Type == REG_DWORD && i->DataLength == 4)
            v = *(ULONG *)i->Data;
    }
    ZwClose(k);
    return v;
}
#define NXUCM_PARAMS L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\nxucm\\Parameters"
#define URS_PARAMS L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Enum\\ACPI\\QCOM0C8B\\0\\Device Parameters"

static void RegDwordFlush(PCWSTR Name, ULONG V)
{
    UNICODE_STRING p;
    OBJECT_ATTRIBUTES oa;
    HANDLE k;
    RegDword(Name, V);
    RtlInitUnicodeString(&p, NXUCM_PARAMS);
    InitializeObjectAttributes(&oa, &p, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&k, KEY_WRITE, &oa))) { ZwFlushKey(k); ZwClose(k); }
}

static void Qscratch(NXM *u, BOOLEAN On)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *r;
    ULONG hs, ss, hs2, ss2;
    if (u->QscrDisabled || u->QscrOn == On)
        return;
    pa.QuadPart = QSCR_PHYS;
    r = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x100, PAGE_NOCACHE | PAGE_READWRITE);
    if (!r)
        return;
    RegDwordFlush(L"QscrPending", 1);   // if this access kills the machine, the next start disables the override
    hs = r[QSCR_HS_PHY_CTRL / 4];
    ss = r[QSCR_SS_PHY_CTRL / 4];
    hs2 = On ? (hs | HS_VBUS_BITS) : (hs & ~HS_VBUS_BITS);
    ss2 = On ? (ss | SS_PWR_BIT) : (ss & ~SS_PWR_BIT);
    r[QSCR_HS_PHY_CTRL / 4] = hs2;
    r[QSCR_SS_PHY_CTRL / 4] = ss2;
    hs2 = r[QSCR_HS_PHY_CTRL / 4];
    ss2 = r[QSCR_SS_PHY_CTRL / 4];
    MmUnmapIoSpace((PVOID)r, 0x100);
    RegDwordFlush(L"QscrPending", 0);
    u->QscrOn = On;
    u->QscrWrites++;
    RegDword(L"QscrHsBefore", hs); RegDword(L"QscrSsBefore", ss);
    RegDword(L"QscrHs", hs2); RegDword(L"QscrSs", ss2);
    RegDword(L"QscrOn", On); RegDword(L"QscrWrites", u->QscrWrites);
}

static NTSTATUS Poll(NXM *u, ULONG Mask, ULONG TimeoutMs, ULONG *Cci, UCHAR *Msg)
{
    UCHAR b[NXUCSI_BLOCK];
    ULONG ms;
    for (ms = 0; ms <= TimeoutMs; ms += 20) {
        if (NT_SUCCESS(Xfer(u, NXUCSI_OP_READ, b))) {
            *Cci = *(ULONG *)(b + 4);
            if (*Cci & Mask) {
                if (Msg)
                    RtlCopyMemory(Msg, b + 16, 16);
                return STATUS_SUCCESS;
            }
        }
        Sleep(20);
    }
    return STATUS_IO_TIMEOUT;
}

// UCSI command: CONTROL write, wait COMMAND_COMPLETE, then ACK_CC_CI (command + connector-change ack)
static NTSTATUS Cmd(NXM *u, ULONGLONG Control, UCHAR *Msg, ULONG *CciOut)
{
    UCHAR b[NXUCSI_BLOCK];
    ULONG cci = 0, ack;
    NTSTATUS s;
    RtlZeroMemory(b, sizeof(b));
    *(ULONGLONG *)(b + 8) = Control;
    s = Xfer(u, NXUCSI_OP_WRITE, b);
    if (NT_SUCCESS(s))
        s = Poll(u, CCI_DONE | CCI_ERR, 3000, &cci, Msg);
    if (CciOut)
        *CciOut = cci;
    ack = 0x04 | (1u << 17) | (CCI_CONN(cci) ? (1u << 16) : 0);
    RtlZeroMemory(b, sizeof(b));
    *(ULONGLONG *)(b + 8) = ack;
    if (NT_SUCCESS(Xfer(u, NXUCSI_OP_WRITE, b))) {
        ULONG c2;
        Poll(u, CCI_ACK, 1000, &c2, NULL);
    }
    if (NT_SUCCESS(s) && (cci & CCI_ERR))
        s = STATUS_UNSUCCESSFUL;
    if (!NT_SUCCESS(s))
        u->CmdFails++;
    return s;
}

static NTSTATUS PpmInit(NXM *u)
{
    UCHAR b[NXUCSI_BLOCK];
    ULONG cci = 0, ms;
    RtlZeroMemory(b, sizeof(b));
    *(ULONGLONG *)(b + 8) = 0x01;   // PPM_RESET; the ADSP needs ~1 s (Linux allows 10 s)
    if (!NT_SUCCESS(Xfer(u, NXUCSI_OP_WRITE, b)))
        return STATUS_DEVICE_NOT_READY;
    for (ms = 0; ms < 10000; ms += 50) {
        RtlZeroMemory(b, sizeof(b));
        if (NT_SUCCESS(Xfer(u, NXUCSI_OP_READ, b)) && (*(ULONG *)(b + 4) & CCI_RESET))
            break;
        Sleep(50);
    }
    u->ResetMs = ms;
    RegDword(L"ResetMs", ms);
    if (ms >= 10000)
        return STATUS_IO_TIMEOUT;
    // SET_NOTIFICATION_ENABLE with the mask Windows' UcmUcsiCx uses (0xDA05: completion, connect/partner/role changes)
    return Cmd(u, 0x05 | (0xDA05ULL << 16), NULL, &cci);
}

static void Refresh(NXM *u)
{
    UCHAR m[16];
    ULONG cci = 0, connected, ptype, pmode, srcing;
    UCM_TYPEC_PARTNER p;
    RtlZeroMemory(m, sizeof(m));
    if (!NT_SUCCESS(Cmd(u, 0x12 | (1ULL << 16), m, &cci)))   // GET_CONNECTOR_STATUS(1)
        return;
    u->Polls++;
    connected = (m[2] >> 3) & 1;
    srcing = (m[2] >> 4) & 1;
    pmode = m[2] & 7;
    ptype = m[3] >> 5;
    RegDword(L"StatusRaw", *(ULONG *)m);
    RegDword(L"Connected", connected);
    switch (ptype) {
    case 1: p = UcmTypeCPartnerDfp; break;
    case 2: p = UcmTypeCPartnerUfp; break;
    case 3: p = UcmTypeCPartnerPoweredCableNoUfp; break;
    case 4: p = UcmTypeCPartnerPoweredCableWithUfp; break;
    case 5: p = UcmTypeCPartnerDebugAccessory; break;
    case 6: p = UcmTypeCPartnerAudioAccessory; break;
    default: p = UcmTypeCPartnerInvalid; break;
    }
    if (u->Attached && (!connected || p != u->Partner)) {
        UcmConnectorTypeCDetach(u->Conn);
        u->Attached = FALSE;
        RegDword(L"Attached", 0);
    }
    if (connected && !u->Attached && p != UcmTypeCPartnerInvalid) {
        UCM_CONNECTOR_TYPEC_ATTACH_PARAMS a;
        NTSTATUS s;
        UCM_CONNECTOR_TYPEC_ATTACH_PARAMS_INIT(&a, p);
        a.CurrentAdvertisement = pmode == 5 ? UcmTypeCCurrent3000mA : pmode == 4 ? UcmTypeCCurrent1500mA :
                                 pmode == 3 ? UcmTypeCCurrent3000mA : UcmTypeCCurrentDefaultUsb;
        a.ChargingState = srcing ? UcmChargingStateNotCharging : UcmChargingStateNominalCharging;
        s = UcmConnectorTypeCAttach(u->Conn, &a);
        RegDword(L"AttachStatus", (ULONG)s);
        if (NT_SUCCESS(s)) {
            u->Attached = TRUE;
            u->Partner = p;
            RegDword(L"Attached", 1);
            RegDword(L"Partner", (ULONG)p);
        }
    }
    // function mode with a host on the other end -> force VBUS valid; otherwise release it (only while URS is still
    // in function mode, so the controller is powered when we touch it)
    if (RegReadAbs(URS_PARAMS, L"RoleSwitchMode", 1) == 2)
        Qscratch(u, (BOOLEAN)(u->Attached && u->Partner == UcmTypeCPartnerDfp));
}

// Debug peek/poke of the USB register windows only (PHYs 0x088E0000-0x088FFFFF, controller 0x0A600000-0x0A6FFFFF):
// Parameters PeekAddr/PeekLen -> PeekData (REG_BINARY); PokeAddr/PokeMask/PokeVal -> read-modify-write, PokeOld/PokeNew.
static BOOLEAN UsbWindow(ULONG A, ULONG L)
{
    return L && L <= 0x1000 && !(A & 3) &&
           ((A >= 0x088E0000 && A + L <= 0x08900000) || (A >= 0x0A600000 && A + L <= 0x0A700000));
}
static void Debug(NXM *u)
{
    ULONG a = RegReadAbs(NXUCM_PARAMS, L"PeekAddr", 0), l = RegReadAbs(NXUCM_PARAMS, L"PeekLen", 0x100);
    PHYSICAL_ADDRESS pa;
    UNREFERENCED_PARAMETER(u);
    if (a) {
        RegDword(L"PeekAddr", 0);
        l = (l + 3) & ~3u;
        if (UsbWindow(a, l)) {
            PUCHAR buf = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, l, 'mcxn');
            volatile ULONG *r;
            pa.QuadPart = a;
            r = buf ? (volatile ULONG *)MmMapIoSpaceEx(pa, l, PAGE_NOCACHE | PAGE_READWRITE) : NULL;
            if (r) {
                ULONG i;
                RegDwordFlush(L"PeekPending", a);
                for (i = 0; i < l / 4; i++)
                    ((ULONG *)buf)[i] = r[i];
                MmUnmapIoSpace((PVOID)r, l);
                RegDwordFlush(L"PeekPending", 0);
                RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxucm\\Parameters", L"PeekData", REG_BINARY, buf, l);
            }
            if (buf) ExFreePoolWithTag(buf, 'mcxn');
        }
    }
    a = RegReadAbs(NXUCM_PARAMS, L"PokeAddr", 0);
    if (a) {
        ULONG m = RegReadAbs(NXUCM_PARAMS, L"PokeMask", 0), v = RegReadAbs(NXUCM_PARAMS, L"PokeVal", 0), o2, n2;
        volatile ULONG *r;
        RegDword(L"PokeAddr", 0);
        if (UsbWindow(a, 4) && m) {
            pa.QuadPart = a;
            r = (volatile ULONG *)MmMapIoSpaceEx(pa, 4, PAGE_NOCACHE | PAGE_READWRITE);
            if (r) {
                RegDwordFlush(L"PeekPending", a);
                o2 = *r;
                *r = (o2 & ~m) | (v & m);
                n2 = *r;
                MmUnmapIoSpace((PVOID)r, 4);
                RegDwordFlush(L"PeekPending", 0);
                RegDword(L"PokeOld", o2); RegDword(L"PokeNew", n2);
            }
        }
    }
}

static VOID Worker(PVOID C)
{
    NXM *u = (NXM *)C;
    PVOID o[2];
    LARGE_INTEGER t;
    NTSTATUS w;
    o[0] = &u->Stop; o[1] = &u->Kick;
    if (RegReadAbs(NXUCM_PARAMS, L"QscrPending", 0) || !RegReadAbs(NXUCM_PARAMS, L"VbusOverride", 1)) {
        u->QscrDisabled = TRUE;   // a previous access did not come back (or disabled by hand)
        RegDword(L"QscrDisabled", 1);
    }
    RegPhase(L"ppm reset");
    while (!NT_SUCCESS(PpmInit(u))) {
        RegPhase(L"ppm reset failed, retrying");
        t.QuadPart = -50000000LL;
        if (KeWaitForSingleObject(&u->Stop, Executive, KernelMode, FALSE, &t) == STATUS_SUCCESS)
            goto out;
    }
    RegPhase(L"running");
    {
        BOOLEAN refresh = TRUE;
        ULONG ticks = 0;
        for (;;) {
            if (refresh) {
                KeWaitForSingleObject(&u->Lock, Executive, KernelMode, FALSE, NULL);
                Refresh(u);
                KeReleaseMutex(&u->Lock, FALSE);
                RegDword(L"Polls", u->Polls); RegDword(L"Kicks", u->Kicks); RegDword(L"CmdFails", u->CmdFails);
                KeClearEvent(&u->Kick);    // drop kicks caused by our own command traffic
                ticks = 0;
            }
            Debug(u);
            t.QuadPart = -10000000LL;
            w = KeWaitForMultipleObjects(2, o, WaitAny, Executive, KernelMode, FALSE, &t, NULL);
            if (w == STATUS_WAIT_0)
                break;
            // connector-change notifications kick us; otherwise poll every 10 s (2 s while a host is attached and
            // the VBUS override is not on yet, so it follows nxlink's role switch quickly)
            refresh = w == STATUS_WAIT_1 ||
                      ++ticks >= ((u->Attached && u->Partner == UcmTypeCPartnerDfp && !u->QscrOn) ? 2u : 10u);
        }
    }
out:
    if (u->Attached) {
        UcmConnectorTypeCDetach(u->Conn);
        u->Attached = FALSE;
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID BridgeCb(PVOID Context, PVOID A1, PVOID A2)
{
    NXM *u = (NXM *)Context;
    UNREFERENCED_PARAMETER(A2);
    // A2 is the CCI the PPM sent; our own commands also notify (completion/ack), only connector changes matter.
    // nxbatt coalesces notifications, so a lost change is picked up by the slow poll.
    if (A1 == NXUCSI_NOTIFY && CCI_CONN((ULONG)(ULONG_PTR)A2)) {
        u->Kicks++;
        KeSetEvent(&u->Kick, 0, FALSE);
    }
}

// Role swaps requested by Windows (e.g. from Settings) are not forwarded to the PPM yet; just accept them.
static NTSTATUS SetDataRole(UCMCONNECTOR C, UCM_DATA_ROLE R)
{
    UNREFERENCED_PARAMETER(C);
    RegDword(L"SetDataRole", (ULONG)R);
    return STATUS_SUCCESS;
}
static NTSTATUS SetPowerRole(UCMCONNECTOR C, UCM_POWER_ROLE R)
{
    UNREFERENCED_PARAMETER(C);
    RegDword(L"SetPowerRole", (ULONG)R);
    return STATUS_SUCCESS;
}

static NTSTATUS Prepare(WDFDEVICE D, WDFCMRESLIST Raw, WDFCMRESLIST Trans)
{
    NXM *u = Ctx(D);
    UCM_CONNECTOR_CONFIG cc;
    UCM_CONNECTOR_TYPEC_CONFIG tc;
    UCM_CONNECTOR_PD_CONFIG pd;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Raw);
    UNREFERENCED_PARAMETER(Trans);
    if (u->Conn)
        return STATUS_SUCCESS;
    UCM_CONNECTOR_TYPEC_CONFIG_INIT(&tc, UcmTypeCOperatingModeDrp | UcmTypeCOperatingModeDfp | UcmTypeCOperatingModeUfp,
                                    UcmTypeCCurrentDefaultUsb | UcmTypeCCurrent1500mA | UcmTypeCCurrent3000mA);
    tc.EvtSetDataRole = SetDataRole;
    UCM_CONNECTOR_PD_CONFIG_INIT(&pd, UcmPowerRoleSink | UcmPowerRoleSource);
    pd.EvtSetPowerRole = SetPowerRole;
    UCM_CONNECTOR_CONFIG_INIT(&cc, 0);
    cc.TypeCConfig = &tc;
    cc.PdConfig = &pd;
    s = UcmConnectorCreate(D, &cc, WDF_NO_OBJECT_ATTRIBUTES, &u->Conn);
    RegDword(L"ConnectorCreate", (ULONG)s);
    return s;
}

static NTSTATUS D0Entry(WDFDEVICE D, WDF_POWER_DEVICE_STATE Prev)
{
    NXM *u = Ctx(D);
    HANDLE h;
    UNREFERENCED_PARAMETER(Prev);
    if (u->Thread)
        return STATUS_SUCCESS;
    KeClearEvent(&u->Stop);
    if (NT_SUCCESS(PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, u))) {
        ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&u->Thread, NULL);
        ZwClose(h);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS D0Exit(WDFDEVICE D, WDF_POWER_DEVICE_STATE Target)
{
    NXM *u = Ctx(D);
    UNREFERENCED_PARAMETER(Target);
    if (u->Thread) {
        KeSetEvent(&u->Stop, 0, FALSE);
        KeWaitForSingleObject(u->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(u->Thread);
        u->Thread = NULL;
    }
    return STATUS_SUCCESS;
}

static VOID Cleanup(WDFOBJECT O)
{
    NXM *u = Ctx(O);
    if (u->Reg) { ExUnregisterCallback(u->Reg); u->Reg = NULL; }
    if (u->Obj) { ObDereferenceObject(u->Obj); u->Obj = NULL; }
}

static NTSTATUS Add(WDFDRIVER Drv, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES a;
    UCM_MANAGER_CONFIG mc;
    WDFDEVICE d;
    NXM *u;
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    NTSTATUS s;
    UNREFERENCED_PARAMETER(Drv);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = Prepare;
    pnp.EvtDeviceD0Entry = D0Entry;
    pnp.EvtDeviceD0Exit = D0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, NXM);
    a.EvtCleanupCallback = Cleanup;
    s = WdfDeviceCreate(&Init, &a, &d);
    if (!NT_SUCCESS(s)) { RegPhase(L"device-create failed"); return s; }
    u = Ctx(d);
    KeInitializeMutex(&u->Lock, 0);
    KeInitializeEvent(&u->Kick, SynchronizationEvent, FALSE);
    KeInitializeEvent(&u->Stop, NotificationEvent, FALSE);
    UCM_MANAGER_CONFIG_INIT(&mc);
    s = UcmInitializeDevice(d, &mc);
    if (!NT_SUCCESS(s)) { RegPhase(L"ucm-init failed"); RegDword(L"Status", (ULONG)s); return s; }
    RtlInitUnicodeString(&n, NXUCSI_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    s = ExCreateCallback(&u->Obj, &oa, TRUE, TRUE);
    if (!NT_SUCCESS(s)) { RegPhase(L"bridge failed"); return s; }
    u->Reg = ExRegisterCallback(u->Obj, BridgeCb, u);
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
