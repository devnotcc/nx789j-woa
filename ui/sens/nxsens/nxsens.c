// nxsens.sys - NX789J motion sensor for Windows (KMDF + VHF): reads the accelerometer from the ADSP's sensor service (QMI service 400,
// protobuf messages, carried by nxbatt) and shows it as a standard HID sensor, so that Windows' own sensor driver does the rest.
// Runs only while Windows asks for data. Message facts from public headers and own captures.
#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>
#include "../nxqrtr_if.h"
#define PARAMS L"nxsens\\Parameters"
int _fltused;

/* HID sensor collection with one 3D accelerometer. Values in 1/1000 g. Windows counts the choices of a selection field from 1 */
enum { REP_NONE = 1, REP_ALL, REP_THRESHOLD, REP_NONE_WAKE, PWR_D0 = 2, PWR_D3 = 5, PWR_D4 = 6, STATE_READY = 2, EV_DATA = 4, EV_POLL = 5 };
static UCHAR gDesc[] = {
    0x05, 0x20, 0x09, 0x01, 0xA1, 0x01,                                     // sensor page, sensor collection
    0x85, 0x01, 0x09, 0x73, 0xA1, 0x00,                                     // report 1: accelerometer 3D
    0x05, 0x20, 0x0A, 0x09, 0x03, 0x15, 0x01, 0x25, 0x03, 0x75, 0x08, 0x95, 0x01, 0xA1, 0x02,   // connection type
        0x0A, 0x30, 0x08, 0x0A, 0x31, 0x08, 0x0A, 0x32, 0x08, 0xB1, 0x00, 0xC0,
    0x0A, 0x16, 0x03, 0x15, 0x01, 0x25, 0x06, 0x75, 0x08, 0x95, 0x01, 0xA1, 0x02,               // reporting state
        0x0A, 0x40, 0x08, 0x0A, 0x41, 0x08, 0x0A, 0x42, 0x08, 0x0A, 0x43, 0x08, 0x0A, 0x44, 0x08, 0x0A, 0x45, 0x08, 0xB1, 0x00, 0xC0,
    0x0A, 0x19, 0x03, 0x15, 0x01, 0x25, 0x06, 0x75, 0x08, 0x95, 0x01, 0xA1, 0x02,               // power state
        0x0A, 0x50, 0x08, 0x0A, 0x51, 0x08, 0x0A, 0x52, 0x08, 0x0A, 0x53, 0x08, 0x0A, 0x54, 0x08, 0x0A, 0x55, 0x08, 0xB1, 0x00, 0xC0,
    0x0A, 0x01, 0x02, 0x15, 0x01, 0x25, 0x07, 0x75, 0x08, 0x95, 0x01, 0xA1, 0x02,               // sensor state
        0x0A, 0x00, 0x08, 0x0A, 0x01, 0x08, 0x0A, 0x02, 0x08, 0x0A, 0x03, 0x08, 0x0A, 0x04, 0x08, 0x0A, 0x05, 0x08, 0x0A, 0x06, 0x08, 0xB1, 0x00, 0xC0,
    0x0A, 0x0E, 0x03, 0x15, 0x00, 0x27, 0xFF, 0xFF, 0xFF, 0xFF, 0x75, 0x20, 0x95, 0x01, 0x55, 0x00, 0xB1, 0x02,   // report interval, ms
    0x0A, 0x52, 0x14, 0x15, 0x00, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x01, 0x55, 0x0D, 0xB1, 0x02,               // change sensitivity
    0x0A, 0x52, 0x24, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x01, 0x55, 0x0D, 0xB1, 0x02,         // largest
    0x0A, 0x52, 0x34, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x01, 0x55, 0x0D, 0xB1, 0x02,         // smallest
    0x0A, 0x01, 0x02, 0x15, 0x01, 0x25, 0x07, 0x75, 0x08, 0x95, 0x01, 0xA1, 0x02,                                 // input: state
        0x0A, 0x00, 0x08, 0x0A, 0x01, 0x08, 0x0A, 0x02, 0x08, 0x0A, 0x03, 0x08, 0x0A, 0x04, 0x08, 0x0A, 0x05, 0x08, 0x0A, 0x06, 0x08, 0x81, 0x00, 0xC0,
    0x0A, 0x02, 0x02, 0x15, 0x01, 0x25, 0x06, 0x75, 0x08, 0x95, 0x01, 0xA1, 0x02,                                 // input: event
        0x0A, 0x10, 0x08, 0x0A, 0x11, 0x08, 0x0A, 0x12, 0x08, 0x0A, 0x13, 0x08, 0x0A, 0x14, 0x08, 0x0A, 0x15, 0x08, 0x81, 0x00, 0xC0,
    0x0A, 0x53, 0x04, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x01, 0x55, 0x0D, 0x81, 0x02,         // X
    0x0A, 0x54, 0x04, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x01, 0x55, 0x0D, 0x81, 0x02,         // Y
    0x0A, 0x55, 0x04, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x01, 0x55, 0x0D, 0x81, 0x02,         // Z
    0xC0, 0xC0 };
#pragma pack(push, 1)
typedef struct { UCHAR Id, Conn, Reporting, Power, State; ULONG Interval; USHORT Sens; SHORT Max, Min; } FEAT;
typedef struct { UCHAR Id, State, Event; SHORT V[3]; } INP;
#pragma pack(pop)

typedef struct {
    WDFDEVICE Dev;
    VHFHANDLE Vhf; BOOLEAN Started;
    KEVENT Wake; volatile LONG Stop; PETHREAD Thread;
    NXQRTR_LINK Link; PCALLBACK_OBJECT Obj;
    KSPIN_LOCK Lock; FEAT F; INP In;                    // under Lock
    volatile LONG HaveSuid, Want, First; ULONG64 Suid[2];
    volatile LONG64 LastData; LONG64 LastReport;
    volatile LONG Events, Reports, Bad, Sets, Gets, Answers;
    USHORT Txn;
    UCHAR Hist[24][16];                                 // last feature reports, for the log
} NXS;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXS, Ctx)

static void RegDw(PCWSTR n, ULONG v) { RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, n, REG_DWORD, &v, sizeof(v)); }
static LONG64 Now(void) { ULONG64 q; return (LONG64)(KeQueryInterruptTimePrecise(&q) / 10000); }

/* ---------- protobuf, only what these messages need ---------- */
typedef struct { const UCHAR *p, *e; } PB;
static BOOLEAN PbVar(PB *b, ULONG64 *v) { ULONG s = 0; *v = 0; while (b->p < b->e && s < 64) { UCHAR c = *b->p++; *v |= (ULONG64)(c & 127) << s; if (c < 128) return TRUE; s += 7; } return FALSE; }
/* next field: number, value (numbers) or bytes (len) */
static BOOLEAN PbNext(PB *b, ULONG *f, ULONG64 *v, PB *in)
{
    ULONG64 k, n; ULONG w;
    if (b->p >= b->e || !PbVar(b, &k)) return FALSE;
    *f = (ULONG)(k >> 3); w = (ULONG)(k & 7); *v = 0; in->p = in->e = b->p;
    if (w == 0) return PbVar(b, v);
    if (w == 1) n = 8; else if (w == 5) n = 4; else if (w != 2 || !PbVar(b, &n)) return FALSE;
    if (n > (ULONG64)(b->e - b->p)) return FALSE;
    in->p = b->p; in->e = b->p + n; b->p += n;
    if (w != 2) RtlCopyMemory(v, in->p, (SIZE_T)n);
    return TRUE;
}
static ULONG PutTag(UCHAR *o, ULONG f, ULONG w) { o[0] = (UCHAR)(f << 3 | w); return 1; }
static ULONG PutSuid(UCHAR *o, ULONG64 a, ULONG64 b) { PutTag(o, 1, 1); RtlCopyMemory(o + 1, &a, 8); PutTag(o + 9, 2, 1); RtlCopyMemory(o + 10, &b, 8); return 18; }
/* request: message id for one sensor, body = standard request payload (< 100 bytes) or NULL */
static BOOLEAN Ask(NXS *s, ULONG64 A, ULONG64 B, ULONG Msg, const UCHAR *Body, ULONG Len)
{
    UCHAR m[200], *p = m + 12; ULONG n = 0, t; USHORT u;
    p[n++] = 0x0A; p[n++] = 18; n += PutSuid(p + n, A, B);
    p[n++] = 0x15; RtlCopyMemory(p + n, &Msg, 4); n += 4;
    p[n++] = 0x1A; p[n++] = 4; p[n++] = 0x08; p[n++] = 1; p[n++] = 0x10; p[n++] = 0;    // for the main processor; delivery: wake
    p[n++] = 0x22; p[n++] = (UCHAR)(Body ? Len + 2 : 0);
    if (Body) { p[n++] = 0x12; p[n++] = (UCHAR)Len; RtlCopyMemory(p + n, Body, Len); n += Len; }
    p[n] = 0x10; p[n + 1] = 1; p[n + 2] = 0; p[n + 3] = 1;                             // TLV 0x10: event format
    t = n + 4 + 5;
    m[0] = 0; ++s->Txn; if (!s->Txn) s->Txn = 1; RtlCopyMemory(m + 1, &s->Txn, 2); m[3] = 0x20; m[4] = 0; u = (USHORT)t; RtlCopyMemory(m + 5, &u, 2);
    m[7] = 1; u = (USHORT)(n + 2); RtlCopyMemory(m + 8, &u, 2); u = (USHORT)n; RtlCopyMemory(m + 10, &u, 2);
    return s->Link.Up && s->Link.Send(s->Link.X, m, 7 + t);
}
static void Report(NXS *s, const float *a)
{
    HID_XFER_PACKET x; INP r; KIRQL q; ULONG i; BOOLEAN send;
    LONG64 now = Now();
    KeAcquireSpinLock(&s->Lock, &q);
    if (!s->First && now - s->LastReport < (LONG64)s->F.Interval - s->F.Interval / 4) { KeReleaseSpinLock(&s->Lock, q); return; }   // the ADSP sends 100 a second at the least
    r = s->In; r.Id = 1; r.State = STATE_READY; r.Event = EV_DATA;
    send = InterlockedExchange(&s->First, 0) != 0;
    for (i = 0; i < 3; i++) {                           // Android: lying face up = +9.8 on Z; Windows: -1 g
        float v = a[i] * -101.9716f; LONG w = (LONG)(v < 0 ? v - 0.5f : v + 0.5f);
        w = w > 32767 ? 32767 : w < -32767 ? -32767 : w;
        if (w - s->In.V[i] >= (LONG)s->F.Sens || s->In.V[i] - w >= (LONG)s->F.Sens) send = TRUE;
        r.V[i] = (SHORT)w;
    }
    if (send) { s->In = r; s->LastReport = now; }
    KeReleaseSpinLock(&s->Lock, q);
    if (!send || !s->Started) return;
    x.reportBuffer = (PUCHAR)&r; x.reportBufferLen = sizeof(r); x.reportId = 1;
    if (NT_SUCCESS(VhfReadReportSubmit(s->Vhf, &x))) InterlockedIncrement(&s->Reports); else InterlockedIncrement(&s->Bad);
}
static void Rx(PVOID C, const UCHAR *m, ULONG len)      // GLINK thread of nxbatt
{
    NXS *s = (NXS *)C; ULONG at = 7, f; ULONG64 v, id[2] = { 0, 0 }; PB msg = { NULL, NULL }, in, x, y; USHORT l;
    if (len < 7) return;
    if (m[0] == 2) { InterlockedIncrement(&s->Answers); return; }
    if (m[0] != 4) return;
    while (at + 3 <= len) { RtlCopyMemory(&l, m + at + 1, 2); if (at + 3 + l > len) return; if (m[at] == 2 && l > 2) { msg.p = m + at + 5; msg.e = m + at + 3 + l; } at += 3 + l; }
    if (!msg.p) return;
    while (PbNext(&msg, &f, &v, &in)) {
        ULONG id32 = 0; PB pay = { NULL, NULL };
        if (f == 1) { x = in; while (PbNext(&x, &f, &v, &y)) if (f == 1 || f == 2) id[f - 1] = v; continue; }
        if (f != 2) continue;
        x = in; while (PbNext(&x, &f, &v, &y)) { if (f == 1) id32 = (ULONG)v; else if (f == 3) pay = y; }
        if (!pay.p) continue;
        if (id32 == 768 && id[0] == 0xABABABABABABABABULL) {                          // answer to "who is accel"
            ULONG64 u[2] = { 0, 0 };
            while (PbNext(&pay, &f, &v, &y)) if (f == 2 && !u[0]) { ULONG g; PB z; while (PbNext(&y, &g, &v, &z)) if (g == 1 || g == 2) u[g - 1] = v; }
            if (u[0] && !s->HaveSuid) { s->Suid[0] = u[0]; s->Suid[1] = u[1]; KeMemoryBarrier(); InterlockedExchange(&s->HaveSuid, 1); KeSetEvent(&s->Wake, 0, FALSE); }
        } else if (id32 == 1025 && s->HaveSuid && id[0] == s->Suid[0] && id[1] == s->Suid[1]) {
            while (PbNext(&pay, &f, &v, &y)) if (f == 1 && y.e - y.p >= 12) { float a[3]; RtlCopyMemory(a, y.p, 12); InterlockedIncrement(&s->Events); s->LastData = Now(); if (s->Want) Report(s, a); break; }
        }
    }
}
static BOOLEAN Wanted(NXS *s, ULONG *Ms)
{
    KIRQL q; BOOLEAN on;
    KeAcquireSpinLock(&s->Lock, &q);
    on = s->F.Reporting > REP_NONE && s->F.Reporting != REP_NONE_WAKE && s->F.Power < PWR_D3;
    *Ms = s->F.Interval; KeReleaseSpinLock(&s->Lock, q);
    *Ms = *Ms < 10 ? 10 : *Ms > 200 ? 200 : *Ms;
    return on;
}
static VOID Worker(PVOID C)
{
    NXS *s = (NXS *)C; ULONG ms, cur = 0, n = 0; LARGE_INTEGER t; LONG64 asked = 0; UNICODE_STRING u; OBJECT_ATTRIBUTES oa;
    RtlInitUnicodeString(&u, NXQRTR_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &u, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    (void)ExCreateCallback(&s->Obj, &oa, TRUE, TRUE);
    while (!s->Stop) {
        BOOLEAN on;
        if (s->Obj && !s->Link.Up) { cur = 0; s->Link.Size = sizeof(s->Link); s->Link.Rx = Rx; s->Link.RxCtx = s; ExNotifyCallback(s->Obj, NXQRTR_GET, &s->Link); }
        on = Wanted(s, &ms);
        InterlockedExchange(&s->Want, on);
        InterlockedExchange(&s->Link.Fast, on && ms < 30);
        if (s->Link.Up && !s->HaveSuid && Now() - asked > 3000) {                     // the ADSP needs some seconds after the start to find it
            static const UCHAR b[] = { 0x0A, 5, 'a', 'c', 'c', 'e', 'l', 0x10, 0, 0x18, 0 };
            if (Ask(s, 0xABABABABABABABABULL, 0xABABABABABABABABULL, 512, b, sizeof(b))) asked = Now();
        }
        if (s->Link.Up && s->HaveSuid) {
            if (on && (cur != ms || Now() - s->LastData > 3000) && Now() - asked > 300) {
                float hz = 1000.0f / (float)ms; UCHAR b[5]; b[0] = 0x0D; RtlCopyMemory(b + 1, &hz, 4);
                if (Ask(s, s->Suid[0], s->Suid[1], 513, b, 5)) { if (!cur) InterlockedExchange(&s->First, 1); cur = ms; asked = Now(); s->LastData = asked; }
            } else if (!on && cur) { if (Ask(s, s->Suid[0], s->Suid[1], 10, NULL, 0)) cur = 0; }
        }
        if (!(n++ % 5)) { RegDw(L"Link", s->Link.Up); RegDw(L"Found", s->HaveSuid); RegDw(L"On", cur); RegDw(L"Events", s->Events); RegDw(L"Reports", s->Reports); RegDw(L"ReportFails", s->Bad); RegDw(L"Sets", s->Sets); RegDw(L"Gets", s->Gets);
            RegDw(L"X", (ULONG)(LONG)s->In.V[0]); RegDw(L"Y", (ULONG)(LONG)s->In.V[1]); RegDw(L"Z", (ULONG)(LONG)s->In.V[2]); RegDw(L"Reporting", s->F.Reporting); RegDw(L"Power", s->F.Power); RegDw(L"Interval", s->F.Interval); RegDw(L"Sens", s->F.Sens); RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, L"Hist", REG_BINARY, s->Hist, sizeof(s->Hist)); }
        t.QuadPart = -(LONGLONG)(s->HaveSuid ? 2000 : 1000) * 10000;
        KeWaitForSingleObject(&s->Wake, Executive, KernelMode, FALSE, &t);
    }
    if (s->Link.Up) { if (cur) { Ask(s, s->Suid[0], s->Suid[1], 10, NULL, 0); t.QuadPart = -200 * 10000; KeDelayExecutionThread(KernelMode, FALSE, &t); } }
    if (s->Obj) { ExNotifyCallback(s->Obj, NXQRTR_PUT, &s->Link); ObDereferenceObject(s->Obj); s->Obj = NULL; }
    PsTerminateSystemThread(0);
}
/* ---------- HID side ---------- */
static VOID GetFeature(PVOID C, VHFOPERATIONHANDLE H, PVOID O, PHID_XFER_PACKET P)
{
    NXS *s = (NXS *)C; KIRQL q; NTSTATUS st = STATUS_INVALID_PARAMETER; UNREFERENCED_PARAMETER(O);
    if (P->reportId == 1 && P->reportBufferLen >= sizeof(FEAT)) { KeAcquireSpinLock(&s->Lock, &q); RtlCopyMemory(P->reportBuffer, &s->F, sizeof(FEAT)); KeReleaseSpinLock(&s->Lock, q); st = STATUS_SUCCESS; }
    InterlockedIncrement(&s->Gets); VhfAsyncOperationComplete(H, st);
}
static VOID SetFeature(PVOID C, VHFOPERATIONHANDLE H, PVOID O, PHID_XFER_PACKET P)
{
    NXS *s = (NXS *)C; KIRQL q; NTSTATUS st = STATUS_INVALID_PARAMETER; FEAT f; UNREFERENCED_PARAMETER(O);
    if (P->reportId == 1 && P->reportBufferLen >= sizeof(FEAT)) {
        RtlCopyMemory(&f, P->reportBuffer, sizeof(f)); RtlCopyMemory(s->Hist[s->Sets % 24], &f, sizeof(f)); s->Hist[s->Sets % 24][15] = (UCHAR)s->Sets;
        KeAcquireSpinLock(&s->Lock, &q);
        s->F.Reporting = f.Reporting; s->F.Power = f.Power; s->F.Sens = f.Sens; if (f.Interval) s->F.Interval = f.Interval;
        KeReleaseSpinLock(&s->Lock, q); st = STATUS_SUCCESS;
        KeSetEvent(&s->Wake, 0, FALSE);
    }
    InterlockedIncrement(&s->Sets); VhfAsyncOperationComplete(H, st);
}
static VOID GetInput(PVOID C, VHFOPERATIONHANDLE H, PVOID O, PHID_XFER_PACKET P)
{
    NXS *s = (NXS *)C; KIRQL q; NTSTATUS st = STATUS_INVALID_PARAMETER; UNREFERENCED_PARAMETER(O);
    if (P->reportId == 1 && P->reportBufferLen >= sizeof(INP)) { INP r; KeAcquireSpinLock(&s->Lock, &q); r = s->In; KeReleaseSpinLock(&s->Lock, q); r.Id = 1; r.State = STATE_READY; r.Event = EV_POLL; RtlCopyMemory(P->reportBuffer, &r, sizeof(r)); st = STATUS_SUCCESS; }
    VhfAsyncOperationComplete(H, st);
}
static EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT Begin;
static NTSTATUS Begin(WDFDEVICE D)
{
    NXS *s = Ctx(D); VHF_CONFIG c; NTSTATUS st; HANDLE h; OBJECT_ATTRIBUTES oa;
    s->Dev = D; KeInitializeEvent(&s->Wake, SynchronizationEvent, FALSE); KeInitializeSpinLock(&s->Lock);
    s->F.Id = 1; s->F.Conn = 1; s->F.Reporting = REP_NONE; s->F.Power = PWR_D0; s->F.State = STATE_READY; s->F.Interval = 100; s->F.Sens = 10; s->F.Max = 16000; s->F.Min = -16000;
    s->In.Id = 1; s->In.State = STATE_READY; s->In.Event = EV_DATA; s->In.V[2] = -1000;
    VHF_CONFIG_INIT(&c, WdfDeviceWdmGetDeviceObject(D), sizeof(gDesc), gDesc);
    c.VhfClientContext = s; c.VendorID = 0x1209; c.ProductID = 0x8752; c.VersionNumber = 1;
    c.EvtVhfAsyncOperationGetFeature = GetFeature; c.EvtVhfAsyncOperationSetFeature = SetFeature; c.EvtVhfAsyncOperationGetInputReport = GetInput;
    st = VhfCreate(&c, &s->Vhf); RegDw(L"VhfCreate", (ULONG)st);
    if (!NT_SUCCESS(st)) return STATUS_SUCCESS;
    st = VhfStart(s->Vhf); RegDw(L"VhfStart", (ULONG)st);
    if (!NT_SUCCESS(st)) { VhfDelete(s->Vhf, TRUE); s->Vhf = NULL; return STATUS_SUCCESS; }
    s->Started = TRUE;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(PsCreateSystemThread(&h, THREAD_ALL_ACCESS, &oa, NULL, NULL, Worker, s))) { ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&s->Thread, NULL); ZwClose(h); }
    return STATUS_SUCCESS;
}
static EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP End;
static VOID End(WDFDEVICE D)
{
    NXS *s = Ctx(D);
    if (s->Thread) { InterlockedExchange(&s->Stop, 1); KeSetEvent(&s->Wake, 0, FALSE); KeWaitForSingleObject(s->Thread, Executive, KernelMode, FALSE, NULL); ObDereferenceObject(s->Thread); s->Thread = NULL; }
    if (s->Vhf) { s->Started = FALSE; VhfDelete(s->Vhf, TRUE); s->Vhf = NULL; }
}
static EVT_WDF_DRIVER_DEVICE_ADD Add;
static NTSTATUS Add(WDFDRIVER Drv, PWDFDEVICE_INIT I)
{
    WDF_PNPPOWER_EVENT_CALLBACKS p; WDF_OBJECT_ATTRIBUTES a; WDFDEVICE d; UNREFERENCED_PARAMETER(Drv);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&p); p.EvtDeviceSelfManagedIoInit = Begin; p.EvtDeviceSelfManagedIoCleanup = End;
    WdfDeviceInitSetPnpPowerEventCallbacks(I, &p);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, NXS);
    return WdfDeviceCreate(&I, &a, &d);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT O, PUNICODE_STRING R)
{
    WDF_DRIVER_CONFIG c;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, PARAMS);
    WDF_DRIVER_CONFIG_INIT(&c, Add);
    return WdfDriverCreate(O, R, WDF_NO_OBJECT_ATTRIBUTES, &c, WDF_NO_HANDLE);
}
void *volatile NxRelocAnchor = (void *)DriverEntry;
