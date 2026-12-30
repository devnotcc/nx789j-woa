// nxhfp: calls and the microphone of Bluetooth headsets on the NX789J (PortCls WaveRT).
// Windows' hands-free driver (BthHFEnum) offers one "HCI bypass" device per paired headset and leaves the sound itself to this driver.
// For each headset we add a pair of sound devices (listen, talk); while one of them runs we ask Windows for the call link, and nxbt hands over
// the link's packets through a kernel callback (nxsco.h). Without a link the streams go on in silence.
// Parameters (Services\nxhfp\Parameters): Wide (1 = offer wide band speech), MicGain (tenths, 10 = x1). Log: C:\Windows\Temp\nxhfp.log
extern "C" {
#include <ntddk.h>
#include <ntstrsafe.h>
#include <windef.h>
}
#define PUT_GUIDS_HERE
#include <initguid.h>
#define NOBITMAP
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <punknown.h>
#include <portcls.h>
#include <wdmguid.h>
#include <bthhfpddi.h>
#define LOG_FILE L"nxhfp.log"
extern "C" {
#include "log.inc"
#include "nxsco.h"
int _fltused = 1;
int _purecall(void) { return 0; }
}
#define VER "0.1.6"
#define TAG 'pHXN'
#define RATE 16000u                             // what Windows always sees; 8 kHz links are converted
#define SLOTS 4
#define MS5 50000LL
#define P5 (RATE / 200)                         // samples in 5 ms

static ULONG Reg(PCWSTR name, ULONG def)
{
    RTL_QUERY_REGISTRY_TABLE q[2] = { };
    ULONG v = def;
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)name; q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD; q[0].DefaultData = &def; q[0].DefaultLength = 4;
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxhfp\\Parameters", q, NULL, NULL);
    return v;
}
static LONGLONG Now(void) { ULONG64 q; return (LONGLONG)KeQueryInterruptTimePrecise(&q); }

/* ---------- streams ---------- */
struct SIDE {
    KSPIN_LOCK lock;
    UCHAR *buf;                                 // NULL = no stream
    ULONG size, frame, notes, piece;            // bytes, bytes per frame, notifications per turn, frames moved last time
    ULONGLONG pos, last;
    LONGLONG at;
    BOOLEAN run, busy;                          // busy: at least ACQUIRE
    PKEVENT ev[8];
    PVOID owner;
};
class Wave; class Topo;
struct SLOT {
    volatile LONG used, dead, conn, want;       // used: taken; dead: headset gone; conn: headset connected; want: streams open
    WCHAR link[320];
    WCHAR name[64], ref[4][24];
    GUID box, inPin, outPin;
    BOOL volume;
    SIDE play, rec;
    KEVENT kick, gone;
    PVOID thread;
    PFILE_OBJECT fo; PDEVICE_OBJECT dev;
    PVOID note;                                 // target device notification
    PIRP irp; KEVENT irpEv; IO_STATUS_BLOCK irpSt; BOOL irpOut, irpIn;
    PUNKNOWN port[4]; Topo *topo[2];
    BOOLEAN open; ULONG codec;
    PCFILTER_DESCRIPTOR tf[2]; PCPIN_DESCRIPTOR tp[2][2];
    ULONG n;
};
static SLOT gSlot[SLOTS];
static PDEVICE_OBJECT gFdo;
static PRESOURCELIST gRes;
static PDRIVER_OBJECT gDrv;
static SLOT *volatile gLive;                    // whose link it is
static volatile LONG gUp, gAir;
static volatile LONGLONG gLastData;
static PCALLBACK_OBJECT gCb; static PVOID gCbReg;
static KSPIN_LOCK gLinkLock;
static ULONG gGain = 10, gMerge = 1, gTrace;     // Merge 0: Windows is not told which Bluetooth device this belongs to
static volatile LONG gRx, gLost, gPeakIn, gPeakOut;

// n samples for the headset. IRQL <= DISPATCH
static void Take(SIDE *s, SHORT *out, ULONG n)
{
    KIRQL irql; ULONG i, k;
    KeAcquireSpinLock(&s->lock, &irql);
    if (s->run && s->buf) {
        ULONG o = (ULONG)(s->pos % s->size), step = s->notes ? s->size / s->notes : 0;
        ULONGLONG was = s->pos;
        for (i = 0; i < n; i++) { if (out) out[i] = *(SHORT *)(s->buf + o); o += s->frame; if (o >= s->size) o = 0; }
        s->last = was; s->pos = was + n * s->frame; s->at = Now(); s->piece = n;
        if (step && s->pos / step != was / step) for (k = 0; k < 8; k++) if (s->ev[k]) KeSetEvent(s->ev[k], 0, FALSE);
    } else if (out) RtlZeroMemory(out, n * 2);
    KeReleaseSpinLock(&s->lock, irql);
}
static void Give(SIDE *s, const SHORT *in, ULONG n)
{
    KIRQL irql; ULONG i, k;
    KeAcquireSpinLock(&s->lock, &irql);
    if (s->run && s->buf) {
        ULONG o = (ULONG)(s->pos % s->size), step = s->notes ? s->size / s->notes : 0;
        ULONGLONG was = s->pos;
        for (i = 0; i < n; i++) { *(SHORT *)(s->buf + o) = in ? in[i] : 0; o += s->frame; if (o >= s->size) o = 0; }
        s->last = was; s->pos = was + n * s->frame; s->at = Now(); s->piece = n;
        if (step && s->pos / step != was / step) for (k = 0; k < 8; k++) if (s->ev[k]) KeSetEvent(s->ev[k], 0, FALSE);
    }
    KeReleaseSpinLock(&s->lock, irql);
}

/* ---------- 8 kHz <-> 16 kHz: a 31 tap half band low-pass ---------- */
#define HB 15
static const SHORT kHb[HB + 1] = { 16384, 10383, 0, -3355, 0, 1884, 0, -1212, 0, 800, 0, -518, 0, 320, 0, -204 };       // Q15, centre first
struct HALF { SHORT h[64]; ULONG p; };
static HALF gUpF, gDownF;
static SHORT Sat(LONG v) { return (SHORT)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
static LONG Fir(HALF *f, SHORT x)
{
    LONGLONG a; ULONG i;
    f->h[f->p & 63] = x; f->p++;
    a = (LONGLONG)f->h[(f->p - 1 - HB) & 63] * kHb[0];
    for (i = 1; i <= HB; i++) if (kHb[i]) a += (LONGLONG)kHb[i] * (f->h[(f->p - 1 - HB + i) & 63] + f->h[(f->p - 1 - HB - i) & 63]);
    return (LONG)(a >> 15);
}

/* ---------- the call link ---------- */
static ULONG gHeard;
static void LinkReset(void)
{
    gHeard = 0;
    RtlZeroMemory(&gUpF, sizeof(gUpF)); RtlZeroMemory(&gDownF, sizeof(gDownF));
    gRx = gLost = gPeakIn = gPeakOut = 0;
}
static void Peak(volatile LONG *p, const SHORT *s, ULONG n) { ULONG i; for (i = 0; i < n; i++) { LONG v = s[i] < 0 ? -s[i] : s[i]; if (v > *p) *p = v; } }
static void Mic(SLOT *s, SHORT *x, ULONG n)
{
    ULONG i;
    // the first tenth of a second is a loud click from most headsets: silence, then 50 ms fade
    for (i = 0; i < n && gHeard < 2400; i++, gHeard++) x[i] = gHeard < 1600 ? 0 : (SHORT)((LONG)x[i] * (LONG)(gHeard - 1600) / 800);
    Peak(&gPeakIn, x, n);
    if (gGain != 10) for (i = 0; i < n; i++) x[i] = Sat((LONG)x[i] * (LONG)gGain / 10);
    Give(&s->rec, x, n);
}
static void Data(SLOT *s, NXSCO_MSG *m)
{
    SHORT a[256], b[256];
    ULONG i, n;
    gRx++; if (m->Lost) gLost++;
    if (m->N > 240) return;
    if (gAir == 2) {                                    // 8 kHz samples
        n = m->N / 2;
        for (i = 0; i < n; i++) {
            SHORT x = m->Rx && !m->Lost ? (SHORT)(m->Rx[2 * i] | (m->Rx[2 * i + 1] << 8)) : 0;
            b[2 * i] = Sat(2 * Fir(&gUpF, x)); b[2 * i + 1] = Sat(2 * Fir(&gUpF, 0));
        }
        Mic(s, b, 2 * n);
        Take(&s->play, a, 2 * n); Peak(&gPeakOut, a, 2 * n);
        for (i = 0; i < n; i++) { SHORT y; (void)Fir(&gDownF, a[2 * i]); y = Sat(Fir(&gDownF, a[2 * i + 1])); m->Tx[2 * i] = (UCHAR)y; m->Tx[2 * i + 1] = (UCHAR)(y >> 8); }
    } else if (gAir == 5) {                             // 16 kHz samples, coded by the chip
        n = m->N / 2;
        for (i = 0; i < n; i++) b[i] = m->Rx && !m->Lost ? (SHORT)(m->Rx[2 * i] | (m->Rx[2 * i + 1] << 8)) : 0;
        Mic(s, b, n);
        Take(&s->play, a, n); Peak(&gPeakOut, a, n);
        for (i = 0; i < n; i++) { m->Tx[2 * i] = (UCHAR)a[i]; m->Tx[2 * i + 1] = (UCHAR)(a[i] >> 8); }
    }
}
static void NTAPI ScoCallback(PVOID, PVOID a1, PVOID a2)
{
    NXSCO_MSG *m = (NXSCO_MSG *)a2;
    KIRQL i;
    if (!m || m->Size != sizeof(*m)) return;
    if ((ULONG_PTR)a1 == NXSCO_LINK) {
        KeAcquireSpinLock(&gLinkLock, &i);
        if (m->Up) { LinkReset(); gAir = m->Air; gLastData = Now(); }
        gUp = m->Up;
        KeReleaseSpinLock(&gLinkLock, i);
        Log("call link %s, kind %u", m->Up ? "up" : "ended", m->Air);
        if (gLive) KeSetEvent(&gLive->kick, 0, FALSE);
    } else if ((ULONG_PTR)a1 == NXSCO_DATA) {
        SLOT *s;
        KeAcquireSpinLock(&gLinkLock, &i);
        s = gLive;
        if (s && gUp) { gLastData = Now(); Data(s, m); }
        KeReleaseSpinLock(&gLinkLock, i);
    }
}

/* ---------- requests to Windows' hands-free driver ---------- */
static NTSTATUS NTAPI AskDone(PDEVICE_OBJECT, PIRP irp, PVOID ctx) { UNREFERENCED_PARAMETER(irp); KeSetEvent((PKEVENT)ctx, 0, FALSE); return STATUS_MORE_PROCESSING_REQUIRED; }
static PIRP AskIrp(SLOT *s, ULONG code, PVOID in, ULONG inl, PVOID out, ULONG outl, PKEVENT ev)
{
    PIRP irp = IoAllocateIrp((CCHAR)(s->dev->StackSize + 1), FALSE);
    PIO_STACK_LOCATION sl;
    if (!irp) return NULL;
    KeClearEvent(ev);
    sl = IoGetNextIrpStackLocation(irp);
    sl->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    sl->FileObject = s->fo;
    sl->Parameters.DeviceIoControl.IoControlCode = code;
    sl->Parameters.DeviceIoControl.InputBufferLength = inl; sl->Parameters.DeviceIoControl.Type3InputBuffer = in;
    sl->Parameters.DeviceIoControl.OutputBufferLength = outl; irp->UserBuffer = out;
    irp->RequestorMode = KernelMode; irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->Tail.Overlay.Thread = PsGetCurrentThread();
    IoSetCompletionRoutine(irp, AskDone, ev, TRUE, TRUE, TRUE);
    return irp;
}
static NTSTATUS Ask(SLOT *s, ULONG code, PVOID in, ULONG inl, PVOID out, ULONG outl, ULONG_PTR *info, ULONG ms)
{
    KEVENT ev; LARGE_INTEGER t; PIRP irp; NTSTATUS st;
    if (!s->fo) return STATUS_DEVICE_NOT_CONNECTED;
    KeInitializeEvent(&ev, NotificationEvent, FALSE);
    irp = AskIrp(s, code, in, inl, out, outl, &ev);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    (void)IoCallDriver(s->dev, irp);
    t.QuadPart = -10000LL * ms;
    if (KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT) { IoCancelIrp(irp); KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL); }
    st = irp->IoStatus.Status; if (info) *info = irp->IoStatus.Information;
    IoFreeIrp(irp);
    return st;
}
static void WatchConn(SLOT *s, BOOL atOnce)      // one request is always waiting for the next change
{
    s->irpIn = atOnce; s->irpOut = FALSE;
    s->irp = AskIrp(s, IOCTL_BTHHFP_DEVICE_GET_CONNECTION_STATUS_UPDATE, &s->irpIn, sizeof(BOOL), &s->irpOut, sizeof(BOOL), &s->irpEv);
    if (s->irp) (void)IoCallDriver(s->dev, s->irp);
}

/* ---------- PortCls objects ---------- */
void *operator new(size_t n, POOL_FLAGS f) { return ExAllocatePool2(f, n, TAG); }
void operator delete(void *p) { if (p) ExFreePoolWithTag(p, TAG); }
void operator delete(void *p, size_t) { if (p) ExFreePoolWithTag(p, TAG); }
#define UNKNOWN_BODY \
    volatile LONG refs = 1; \
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs); } \
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&refs); if (!r) delete this; return (ULONG)r; } \
    STDMETHODIMP_(NTSTATUS) QueryInterface(REFIID iid, PVOID *o) override;

static KSDATARANGE_AUDIO kPcm[1] = {
    { { sizeof(KSDATARANGE_AUDIO), KSDATARANGE_ATTRIBUTES, 0, 0, { STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO) }, { STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM) }, { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX) } }, 1, 16, 16, RATE, RATE } };
// Windows only joins the headset's listening half with its music output if the pins name their signal processing modes
static KSATTRIBUTE kMode = { sizeof(KSATTRIBUTE), 0, { STATICGUIDOF(KSATTRIBUTEID_AUDIOSIGNALPROCESSING_MODE) } };
static PKSATTRIBUTE kModeP[1] = { &kMode };
static KSATTRIBUTE_LIST kModes = { 1, kModeP };
static const GUID kModeIds[2] = { { STATICGUIDOF(AUDIO_SIGNALPROCESSINGMODE_DEFAULT) }, { STATICGUIDOF(AUDIO_SIGNALPROCESSINGMODE_RAW) } };
static PKSDATARANGE kPcmP[2] = { (PKSDATARANGE)&kPcm[0], (PKSDATARANGE)&kModes };
static KSDATARANGE kBridge[1] = { { sizeof(KSDATARANGE), 0, 0, 0, { STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO) }, { STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG) }, { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE) } } };
static PKSDATARANGE kBridgeP[1] = { &kBridge[0] };
static const PCPIN_DESCRIPTOR kPlayPins[2] = {
    { 1, 1, 0, NULL, { 0, NULL, 0, NULL, 2, kPcmP, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_SINK, &KSCATEGORY_AUDIO, NULL, { 0 } } },
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, NULL, { 0 } } } };
static const PCPIN_DESCRIPTOR kRecPins[2] = {
    { 1, 1, 0, NULL, { 0, NULL, 0, NULL, 2, kPcmP, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_SINK, &KSCATEGORY_AUDIO, NULL, { 0 } } },
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, NULL, { 0 } } } };
static const PCNODE_DESCRIPTOR kDac[1] = { { 0, NULL, &KSNODETYPE_DAC, NULL } }, kAdc[1] = { { 0, NULL, &KSNODETYPE_ADC, NULL } };
static const PCCONNECTION_DESCRIPTOR kPlayConn[2] = { { PCFILTER_NODE, 0, 0, 1 }, { 0, 0, PCFILTER_NODE, 1 } };
static const PCCONNECTION_DESCRIPTOR kRecConn[2] = { { PCFILTER_NODE, 1, 0, 1 }, { 0, 0, PCFILTER_NODE, 0 } };
static const PCCONNECTION_DESCRIPTOR kTopoConn[1] = { { PCFILTER_NODE, 0, PCFILTER_NODE, 1 } };
static PCFILTER_DESCRIPTOR kPlayF = { 0, NULL, sizeof(PCPIN_DESCRIPTOR), 2, kPlayPins, sizeof(PCNODE_DESCRIPTOR), 1, kDac, 2, kPlayConn, 0, NULL };
static PCFILTER_DESCRIPTOR kRecF = { 0, NULL, sizeof(PCPIN_DESCRIPTOR), 2, kRecPins, sizeof(PCNODE_DESCRIPTOR), 1, kAdc, 2, kRecConn, 0, NULL };

class Stream : public IMiniportWaveRTStreamNotification {
public:
    UNKNOWN_BODY
    IMP_IMiniportWaveRTStream;
    IMP_IMiniportWaveRTStreamNotification;
    PPORTWAVERTSTREAM port = NULL;
    SLOT *slot = NULL;
    SIDE *sd = NULL;
    PVOID va = NULL;
    void Clear(void) {
        KIRQL i;
        KeAcquireSpinLock(&sd->lock, &i);
        if (sd->owner == this) { sd->run = sd->busy = FALSE; sd->buf = NULL; RtlZeroMemory(sd->ev, sizeof(sd->ev)); sd->pos = sd->last = 0; sd->owner = NULL; }
        KeReleaseSpinLock(&sd->lock, i);
        KeSetEvent(&slot->kick, 0, FALSE);
    }
    virtual ~Stream() { if (sd) { Log("%s closed", sd == &slot->rec ? "microphone" : "earpiece"); Clear(); } if (port) port->Release(); }
};
STDMETHODIMP_(NTSTATUS) Stream::QueryInterface(REFIID iid, PVOID *o)
{
    if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_IMiniportWaveRTStream) || IsEqualGUID(iid, IID_IMiniportWaveRTStreamNotification)) { *o = (IMiniportWaveRTStreamNotification *)this; AddRef(); return STATUS_SUCCESS; }
    *o = NULL; return STATUS_INVALID_PARAMETER;
}
static BOOLEAN Format(PKSDATAFORMAT f)
{
    WAVEFORMATEX *w = &((KSDATAFORMAT_WAVEFORMATEX *)f)->WaveFormatEx;
    if (f->FormatSize < sizeof(KSDATAFORMAT_WAVEFORMATEX) || !IsEqualGUID(f->Specifier, KSDATAFORMAT_SPECIFIER_WAVEFORMATEX)) return FALSE;
    if (w->nChannels != 1 || w->nSamplesPerSec != RATE || w->wBitsPerSample != 16 || w->nBlockAlign != 2) return FALSE;
    if (w->wFormatTag == WAVE_FORMAT_EXTENSIBLE) return f->FormatSize >= sizeof(KSDATAFORMAT) + sizeof(WAVEFORMATEXTENSIBLE) && IsEqualGUID(((WAVEFORMATEXTENSIBLE *)w)->SubFormat, KSDATAFORMAT_SUBTYPE_PCM);
    return w->wFormatTag == WAVE_FORMAT_PCM;
}
STDMETHODIMP_(NTSTATUS) Stream::SetFormat(PKSDATAFORMAT) { return STATUS_INVALID_DEVICE_REQUEST; }
STDMETHODIMP_(NTSTATUS) Stream::SetState(KSSTATE st)
{
    KIRQL i;
    KeAcquireSpinLock(&sd->lock, &i);
    if (sd->owner == this) {
        sd->busy = st != KSSTATE_STOP;
        if (st == KSSTATE_RUN && sd->buf) { sd->last = sd->pos; sd->at = Now(); sd->run = TRUE; }
        else { sd->run = FALSE; sd->last = sd->pos; if (st == KSSTATE_STOP) sd->pos = sd->last = 0; }
    }
    KeReleaseSpinLock(&sd->lock, i);
    KeSetEvent(&slot->kick, 0, FALSE);
    return STATUS_SUCCESS;
}
STDMETHODIMP_(NTSTATUS) Stream::GetPosition(PKSAUDIO_POSITION p)
{
    KIRQL i; ULONGLONG at;
    KeAcquireSpinLock(&sd->lock, &i);
    at = sd->pos;
    if (sd->run && sd->pos > sd->last) at = min(sd->last + (ULONGLONG)(max(Now() - sd->at, 0LL)) * RATE / 10000000 * sd->frame, sd->pos);
    p->PlayOffset = sd->size ? at % sd->size : 0; p->WriteOffset = sd->size ? sd->pos % sd->size : 0;
    KeReleaseSpinLock(&sd->lock, i);
    return STATUS_SUCCESS;
}
STDMETHODIMP_(NTSTATUS) Stream::AllocateBufferWithNotification(ULONG n, ULONG want, PMDL *mdl, ULONG *size, ULONG *off, MEMORY_CACHING_TYPE *ct)
{
    PHYSICAL_ADDRESS hi; ULONG unit = 2 * max(n, 1u), sz; PMDL m; KIRQL i;
    if (want < unit || want > 0x100000 || n > 2) return STATUS_INVALID_PARAMETER;
    sz = max(want, 2u * 2 * RATE / 100);                // two times 10 ms
    sz = (sz + unit - 1) / unit * unit;
    hi.QuadPart = -1;
    m = port->AllocatePagesForMdl(hi, (sz + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1));
    if (!m) return STATUS_INSUFFICIENT_RESOURCES;
    va = port->MapAllocatedPages(m, MmCached);
    if (!va) { port->FreePagesFromMdl(m); return STATUS_INSUFFICIENT_RESOURCES; }
    RtlZeroMemory(va, sz);
    KeAcquireSpinLock(&sd->lock, &i);
    sd->buf = (UCHAR *)va; sd->size = sz; sd->frame = 2; sd->notes = n; sd->pos = sd->last = 0; sd->run = FALSE;
    KeReleaseSpinLock(&sd->lock, i);
    *mdl = m; *size = sz; *off = 0; *ct = MmCached;
    return STATUS_SUCCESS;
}
STDMETHODIMP_(VOID) Stream::FreeBufferWithNotification(PMDL m, ULONG)
{
    KIRQL i;
    KeAcquireSpinLock(&sd->lock, &i); if (sd->owner == this) { sd->run = FALSE; sd->buf = NULL; } KeReleaseSpinLock(&sd->lock, i);
    if (va) { port->UnmapAllocatedPages(va, m); va = NULL; }
    if (m) port->FreePagesFromMdl(m);
}
STDMETHODIMP_(NTSTATUS) Stream::AllocateAudioBuffer(ULONG want, PMDL *m, ULONG *s, ULONG *o, MEMORY_CACHING_TYPE *c) { return AllocateBufferWithNotification(0, want, m, s, o, c); }
STDMETHODIMP_(VOID) Stream::FreeAudioBuffer(PMDL m, ULONG s) { FreeBufferWithNotification(m, s); }
STDMETHODIMP_(NTSTATUS) Stream::RegisterNotificationEvent(PKEVENT e)
{
    KIRQL i; ULONG k; NTSTATUS st = STATUS_INSUFFICIENT_RESOURCES;
    KeAcquireSpinLock(&sd->lock, &i);
    for (k = 0; k < 8; k++) if (!sd->ev[k]) { sd->ev[k] = e; st = STATUS_SUCCESS; break; }
    KeReleaseSpinLock(&sd->lock, i);
    return st;
}
STDMETHODIMP_(NTSTATUS) Stream::UnregisterNotificationEvent(PKEVENT e)
{
    KIRQL i; ULONG k; NTSTATUS st = STATUS_NOT_FOUND;
    KeAcquireSpinLock(&sd->lock, &i);
    for (k = 0; k < 8; k++) if (sd->ev[k] == e) { sd->ev[k] = NULL; st = STATUS_SUCCESS; }
    KeReleaseSpinLock(&sd->lock, i);
    return st;
}
STDMETHODIMP_(VOID) Stream::GetHWLatency(KSRTAUDIO_HWLATENCY *l) { l->FifoSize = 240; l->ChipsetDelay = 0; l->CodecDelay = 300000; }
STDMETHODIMP_(NTSTATUS) Stream::GetPositionRegister(KSRTAUDIO_HWREGISTER *) { return STATUS_NOT_IMPLEMENTED; }
STDMETHODIMP_(NTSTATUS) Stream::GetClockRegister(KSRTAUDIO_HWREGISTER *) { return STATUS_NOT_IMPLEMENTED; }

class Wave : public IMiniportWaveRT, public IMiniportAudioSignalProcessing {
public:
    UNKNOWN_BODY
    IMP_IMiniportWaveRT;
    IMP_IMiniportAudioSignalProcessing;
    BOOLEAN mic = FALSE; SLOT *slot = NULL;
    virtual ~Wave() { }
};
STDMETHODIMP_(NTSTATUS) Wave::QueryInterface(REFIID iid, PVOID *o)
{
    if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_IMiniport) || IsEqualGUID(iid, IID_IMiniportWaveRT)) { *o = (IMiniportWaveRT *)this; AddRef(); return STATUS_SUCCESS; }
    if (IsEqualGUID(iid, IID_IMiniportAudioSignalProcessing)) { *o = (IMiniportAudioSignalProcessing *)this; AddRef(); return STATUS_SUCCESS; }
    *o = NULL; return STATUS_INVALID_PARAMETER;
}
STDMETHODIMP_(NTSTATUS) Wave::GetModes(ULONG pin, GUID *m, ULONG *n)
{
    ULONG had = *n;
    if (pin != 0) return STATUS_NOT_SUPPORTED;
    *n = RTL_NUMBER_OF(kModeIds);
    if (!m) return STATUS_SUCCESS;
    if (had < RTL_NUMBER_OF(kModeIds)) return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(m, kModeIds, sizeof(kModeIds));
    return STATUS_SUCCESS;
}
STDMETHODIMP_(NTSTATUS) Wave::GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = mic ? &kRecF : &kPlayF; return STATUS_SUCCESS; }
STDMETHODIMP_(NTSTATUS) Wave::DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG) { return STATUS_NOT_IMPLEMENTED; }
STDMETHODIMP_(NTSTATUS) Wave::Init(PUNKNOWN, PRESOURCELIST, PPORTWAVERT) { return STATUS_SUCCESS; }
STDMETHODIMP_(NTSTATUS) Wave::GetDeviceDescription(PDEVICE_DESCRIPTION d)
{
    RtlZeroMemory(d, sizeof(*d));
    d->Version = DEVICE_DESCRIPTION_VERSION; d->Master = TRUE; d->ScatterGather = TRUE; d->Dma32BitAddresses = TRUE; d->InterfaceType = PCIBus; d->MaximumLength = 0xFFFFFFFF;
    return STATUS_SUCCESS;
}
STDMETHODIMP_(NTSTATUS) Wave::NewStream(PMINIPORTWAVERTSTREAM *out, PPORTWAVERTSTREAM port, ULONG pin, BOOLEAN capture, PKSDATAFORMAT f)
{
    Stream *s; SIDE *sd = mic ? &slot->rec : &slot->play; KIRQL i; BOOLEAN taken;
    *out = NULL;
    if (pin != 0 || capture != mic) return STATUS_INVALID_PARAMETER;
    if (slot->dead) return STATUS_DEVICE_NOT_CONNECTED;
    if (!Format(f)) { Log("format refused"); return STATUS_NO_MATCH; }
    s = new (POOL_FLAG_NON_PAGED) Stream;
    if (!s) return STATUS_INSUFFICIENT_RESOURCES;
    // PortCls allows one stream per pin and may let go of the last one a little late: the new one takes over
    KeAcquireSpinLock(&sd->lock, &i); taken = sd->owner != NULL; sd->run = sd->busy = FALSE; sd->buf = NULL; RtlZeroMemory(sd->ev, sizeof(sd->ev)); sd->pos = sd->last = 0; sd->owner = s; KeReleaseSpinLock(&sd->lock, i);
    s->slot = slot; s->sd = sd; s->port = port; port->AddRef();
    *out = s;
    Log("%s opened%s", mic ? "microphone" : "earpiece", taken ? " (takes over)" : "");
    return STATUS_SUCCESS;
}

/* the topology side also answers "is it plugged in" and Windows' connect / disconnect commands */
class Topo : public IMiniportTopology {
public:
    UNKNOWN_BODY
    IMP_IMiniportTopology;
    BOOLEAN mic = FALSE; SLOT *slot = NULL; PPORTEVENTS ev = NULL;
    virtual ~Topo() { if (ev) ev->Release(); }
};
STDMETHODIMP_(NTSTATUS) Topo::QueryInterface(REFIID iid, PVOID *o)
{
    if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_IMiniport) || IsEqualGUID(iid, IID_IMiniportTopology)) { *o = (IMiniportTopology *)this; AddRef(); return STATUS_SUCCESS; }
    *o = NULL; return STATUS_INVALID_PARAMETER;
}
STDMETHODIMP_(NTSTATUS) Topo::GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = &slot->tf[mic ? 1 : 0]; return STATUS_SUCCESS; }
STDMETHODIMP_(NTSTATUS) Topo::DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG) { return STATUS_NOT_IMPLEMENTED; }
STDMETHODIMP_(NTSTATUS) Topo::Init(PUNKNOWN, PRESOURCELIST, PPORTTOPOLOGY port) { (void)port->QueryInterface(IID_IPortEvents, (PVOID *)&ev); return STATUS_SUCCESS; }

static NTSTATUS Room(PPCPROPERTY_REQUEST r, ULONG need)
{
    if (!r->ValueSize) { r->ValueSize = need; return STATUS_BUFFER_OVERFLOW; }
    return r->ValueSize < need ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
}
static NTSTATUS Support(PPCPROPERTY_REQUEST r, ULONG flags)
{
    if (r->ValueSize < sizeof(ULONG)) return Room(r, sizeof(ULONG));
    *(ULONG *)r->Value = flags; r->ValueSize = sizeof(ULONG);
    return STATUS_SUCCESS;
}
static NTSTATUS JackProp(PPCPROPERTY_REQUEST r)
{
    Topo *t = (Topo *)(IMiniportTopology *)r->MajorTarget;
    ULONG id = r->PropertyItem->Id, pin, bridge = t->mic ? 0 : 1;
    NTSTATUS st;
    if (gTrace) Log("%s asked for jack %u, verb %x, size %u, pin %d", t->mic ? "mic" : "play", id, r->Verb, r->ValueSize, r->InstanceSize >= 4 ? *(LONG *)r->Instance : -1);
    if (r->Verb & KSPROPERTY_TYPE_BASICSUPPORT) return Support(r, KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET);
    if (!(r->Verb & KSPROPERTY_TYPE_GET)) return STATUS_INVALID_DEVICE_REQUEST;
    if (r->InstanceSize < sizeof(ULONG)) return STATUS_INVALID_PARAMETER;
    pin = *(ULONG *)r->Instance;
    if (pin != bridge) return STATUS_INVALID_PARAMETER;
    if (id == KSPROPERTY_JACK_DESCRIPTION) {
        KSMULTIPLE_ITEM *h = (KSMULTIPLE_ITEM *)r->Value; KSJACK_DESCRIPTION *d = (KSJACK_DESCRIPTION *)(h + 1);
        ULONG n = sizeof(*h) + sizeof(*d);
        if (!NT_SUCCESS(st = Room(r, n)) || st == STATUS_BUFFER_OVERFLOW) return st;
        h->Size = n; h->Count = 1;
        d->ChannelMapping = KSAUDIO_SPEAKER_MONO; d->Color = 0; d->ConnectionType = eConnTypeOtherDigital; d->GeoLocation = eGeoLocNotApplicable;
        d->GenLocation = eGenLocOther; d->PortConnection = ePortConnUnknown; d->IsConnected = t->slot->conn && !t->slot->dead;
        r->ValueSize = n; return STATUS_SUCCESS;
    }
    if (id == KSPROPERTY_JACK_DESCRIPTION2) {
        KSMULTIPLE_ITEM *h = (KSMULTIPLE_ITEM *)r->Value; KSJACK_DESCRIPTION2 *d = (KSJACK_DESCRIPTION2 *)(h + 1);
        ULONG n = sizeof(*h) + sizeof(*d);
        if (!NT_SUCCESS(st = Room(r, n)) || st == STATUS_BUFFER_OVERFLOW) return st;
        h->Size = n; h->Count = 1; d->DeviceStateInfo = 0; d->JackCapabilities = JACKDESC2_PRESENCE_DETECT_CAPABILITY;
        r->ValueSize = n; return STATUS_SUCCESS;
    }
    if (id == KSPROPERTY_JACK_CONTAINERID) {
        if (!gMerge) return STATUS_NOT_FOUND;
        if (!NT_SUCCESS(st = Room(r, sizeof(GUID))) || st == STATUS_BUFFER_OVERFLOW) return st;
        *(GUID *)r->Value = t->slot->box; r->ValueSize = sizeof(GUID); return STATUS_SUCCESS;
    }
    return STATUS_INVALID_DEVICE_REQUEST;
}
static NTSTATUS BtProp(PPCPROPERTY_REQUEST r)
{
    Topo *t = (Topo *)(IMiniportTopology *)r->MajorTarget;
    NTSTATUS st;
    if (r->Verb & KSPROPERTY_TYPE_BASICSUPPORT) return Support(r, KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET);
    if (!(r->Verb & KSPROPERTY_TYPE_GET)) return STATUS_INVALID_DEVICE_REQUEST;
    InterlockedIncrement((volatile LONG *)&t->slot->n);
    st = t->slot->dead ? STATUS_DEVICE_NOT_CONNECTED : Ask(t->slot, r->PropertyItem->Id == KSPROPERTY_ONESHOT_RECONNECT ? IOCTL_BTHHFP_DEVICE_REQUEST_CONNECT : IOCTL_BTHHFP_DEVICE_REQUEST_DISCONNECT, NULL, 0, NULL, 0, NULL, 3000);
    InterlockedDecrement((volatile LONG *)&t->slot->n);
    Log("Windows asks to %s: %x", r->PropertyItem->Id == KSPROPERTY_ONESHOT_RECONNECT ? "connect" : "disconnect", st);
    r->ValueSize = 0;
    return st;
}
static NTSTATUS JackEvent(PPCEVENT_REQUEST r)
{
    Topo *t = (Topo *)(IMiniportTopology *)r->MajorTarget;
    if (r->Verb == PCEVENT_VERB_ADD) { if (t->ev) t->ev->AddEventToEventList(r->EventEntry); }
    else if (r->Verb == PCEVENT_VERB_REMOVE || r->Verb == PCEVENT_VERB_SUPPORT) { }
    else return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}
static const PCPROPERTY_ITEM kFilt[5] = {
    { &KSPROPSETID_Jack, KSPROPERTY_JACK_DESCRIPTION, KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_BASICSUPPORT, JackProp },
    { &KSPROPSETID_Jack, KSPROPERTY_JACK_DESCRIPTION2, KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_BASICSUPPORT, JackProp },
    { &KSPROPSETID_Jack, KSPROPERTY_JACK_CONTAINERID, KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_BASICSUPPORT, JackProp },
    { &KSPROPSETID_BtAudio, KSPROPERTY_ONESHOT_RECONNECT, KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_BASICSUPPORT, BtProp },
    { &KSPROPSETID_BtAudio, KSPROPERTY_ONESHOT_DISCONNECT, KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_BASICSUPPORT, BtProp } };
static const PCEVENT_ITEM kEv[1] = { { &KSEVENTSETID_PinCapsChange, KSEVENT_PINCAPS_JACKINFOCHANGE, KSEVENT_TYPE_ENABLE | KSEVENT_TYPE_BASICSUPPORT, JackEvent } };
static const PCAUTOMATION_TABLE kFiltA = { sizeof(PCPROPERTY_ITEM), 5, kFilt, sizeof(PCMETHOD_ITEM), 0, NULL, sizeof(PCEVENT_ITEM), 1, kEv, 0 };

/* ---------- one headset ---------- */
static const PCWSTR kNames[4] = { L"HfpPlayTopo", L"HfpPlayWave", L"HfpMicTopo", L"HfpMicWave" };
static void SetName(PCWSTR ref, const GUID *cat, PCWSTR name)          // the name Windows shows, e.g. "Headset (LinkBuds S)"
{
    UNICODE_STRING r, l, v; HANDLE k; PDEVICE_OBJECT pdo = NULL;
    if (!NT_SUCCESS(PcGetPhysicalDeviceObject(gFdo, &pdo))) return;
    RtlInitUnicodeString(&r, ref); RtlInitUnicodeString(&v, L"FriendlyName");
    if (!NT_SUCCESS(IoRegisterDeviceInterface(pdo, cat, &r, &l))) return;
    if (NT_SUCCESS(IoOpenDeviceInterfaceRegistryKey(&l, KEY_SET_VALUE, &k))) { ZwSetValueKey(k, &v, 0, REG_SZ, (PVOID)name, (ULONG)(wcslen(name) + 1) * 2); ZwClose(k); }
    RtlFreeUnicodeString(&l);
}
static void Unsub(PUNKNOWN *p)
{
    IUnregisterSubdevice *u = NULL;
    if (!*p) return;
    if (NT_SUCCESS((*p)->QueryInterface(IID_IUnregisterSubdevice, (PVOID *)&u))) { (void)u->UnregisterSubdevice(gFdo, *p); u->Release(); }
    (*p)->Release(); *p = NULL;
}
static void Unconn(PUNKNOWN a, ULONG pa, PUNKNOWN b, ULONG pb)
{
    IUnregisterPhysicalConnection *u = NULL;
    if (!a || !b) return;
    if (NT_SUCCESS(a->QueryInterface(IID_IUnregisterPhysicalConnection, (PVOID *)&u))) { (void)u->UnregisterPhysicalConnection(gFdo, a, pa, b, pb); u->Release(); }
}
static NTSTATUS Sub(REFGUID portClass, PUNKNOWN mini, PCWSTR name, PUNKNOWN *out)
{
    PPORT port = NULL;
    NTSTATUS st = PcNewPort(&port, portClass);
    if (NT_SUCCESS(st)) st = port->Init(gFdo, NULL, mini, NULL, gRes);
    if (NT_SUCCESS(st)) st = PcRegisterSubdevice(gFdo, (PWSTR)name, port);
    if (NT_SUCCESS(st)) *out = port; else if (port) port->Release();
    Log("%S: %x", name, st);
    return st;
}
static NTSTATUS DevicesUp(SLOT *s)
{
    ULONG d, num = (ULONG)(s - gSlot); NTSTATUS st = STATUS_SUCCESS;
    WCHAR (*nm)[24] = s->ref;           // KS keeps the pointers, not the text
    for (d = 0; d < 4; d++) RtlStringCbPrintfW(nm[d], sizeof(nm[d]), L"%s%u", kNames[d], num);
    for (d = 0; d < 2; d++) {
        PCPIN_DESCRIPTOR *p = s->tp[d];
        RtlZeroMemory(p, sizeof(s->tp[d]));
        for (ULONG k = 0; k < 2; k++) {
            p[k].KsPinDescriptor.DataRangesCount = 1; p[k].KsPinDescriptor.DataRanges = kBridgeP;
            p[k].KsPinDescriptor.DataFlow = k ? KSPIN_DATAFLOW_OUT : KSPIN_DATAFLOW_IN; p[k].KsPinDescriptor.Communication = KSPIN_COMMUNICATION_NONE;
            p[k].KsPinDescriptor.Category = &KSCATEGORY_AUDIO;
        }
        p[d ? 0 : 1].KsPinDescriptor.Category = d ? &s->inPin : &s->outPin;
        PCFILTER_DESCRIPTOR f = { 0, &kFiltA, sizeof(PCPIN_DESCRIPTOR), 2, p, sizeof(PCNODE_DESCRIPTOR), 0, NULL, 1, kTopoConn, 0, NULL };
        s->tf[d] = f;
    }
    for (d = 0; d < 2 && NT_SUCCESS(st); d++) {
        Topo *t = new (POOL_FLAG_NON_PAGED) Topo; Wave *w = new (POOL_FLAG_NON_PAGED) Wave;
        SetName(nm[2 * d], &KSCATEGORY_AUDIO, s->name); SetName(nm[2 * d], &KSCATEGORY_TOPOLOGY, s->name);
        SetName(nm[2 * d + 1], &KSCATEGORY_AUDIO, s->name); SetName(nm[2 * d + 1], d ? &KSCATEGORY_CAPTURE : &KSCATEGORY_RENDER, s->name); SetName(nm[2 * d + 1], &KSCATEGORY_REALTIME, s->name);
        if (!t || !w) st = STATUS_INSUFFICIENT_RESOURCES;
        if (NT_SUCCESS(st)) { t->mic = w->mic = d == 1; t->slot = w->slot = s; st = Sub(CLSID_PortTopology, t, nm[2 * d], &s->port[2 * d]); }
        if (NT_SUCCESS(st)) { s->topo[d] = t; t->AddRef(); st = Sub(CLSID_PortWaveRT, (IMiniportWaveRT *)w, nm[2 * d + 1], &s->port[2 * d + 1]); }
        if (NT_SUCCESS(st)) st = d ? PcRegisterPhysicalConnection(gFdo, s->port[2], 1, s->port[3], 1) : PcRegisterPhysicalConnection(gFdo, s->port[1], 1, s->port[0], 0);
        if (t) t->Release();
        if (w) w->Release();
    }
    return st;
}
static void DevicesDown(SLOT *s)
{
    ULONG d;
    Unconn(s->port[1], 1, s->port[0], 0); Unconn(s->port[2], 1, s->port[3], 1);
    for (d = 0; d < 4; d++) Unsub(&s->port[3 - d]);
    for (d = 0; d < 2; d++) if (s->topo[d]) { s->topo[d]->Release(); s->topo[d] = NULL; }
}
static void LinkClose(SLOT *s)
{
    KIRQL i;
    if (s->open) {
        NTSTATUS st = Ask(s, IOCTL_BTHHFP_STREAM_CLOSE, NULL, 0, NULL, 0, NULL, 3000);
        Log("link closed: %x; %d packets, %d lost, loudest in %d out %d", st, gRx, gLost, gPeakIn, gPeakOut);
        s->open = FALSE;
    }
    KeAcquireSpinLock(&gLinkLock, &i); if (gLive == s) gLive = NULL; KeReleaseSpinLock(&gLinkLock, i);
}
static BOOLEAN LinkOpen(SLOT *s)
{
    KIRQL i; NTSTATUS st; BOOLEAN mine; HFP_BYPASS_CODEC_ID_VERSION v = REQ_HFP_BYPASS_CODEC_ID_V1; HFP_BYPASS_CODEC_ID_V1 c = { }; LONGLONG t0 = Now();
    KeAcquireSpinLock(&gLinkLock, &i); mine = !gLive || gLive == s; if (mine) gLive = s; KeReleaseSpinLock(&gLinkLock, i);
    if (!mine) { Log("another headset has the link"); return FALSE; }
    gGain = min(max(Reg(L"MicGain", 10), 1u), 80u);
    st = Ask(s, IOCTL_BTHHFP_STREAM_OPEN, NULL, 0, NULL, 0, NULL, 12000);
    if (!NT_SUCCESS(st)) { Log("no call link: %x", st); LinkClose(s); return FALSE; }
    s->open = TRUE;
    st = Ask(s, IOCTL_BTHHFP_DEVICE_GET_CODEC_ID, &v, sizeof(v), &c, sizeof(c), NULL, 2000); s->codec = c.CodecId;
    Log("call link open after %u ms, codec %u (%x)", (ULONG)((Now() - t0) / 10000), c.CodecId, st);
    return TRUE;
}
static NTSTATUS NTAPI TargetChange(PVOID n, PVOID ctx)
{
    SLOT *s = (SLOT *)ctx; TARGET_DEVICE_REMOVAL_NOTIFICATION *t = (TARGET_DEVICE_REMOVAL_NOTIFICATION *)n; LARGE_INTEGER w;
    if (IsEqualGUID(t->Event, GUID_TARGET_DEVICE_QUERY_REMOVE) || IsEqualGUID(t->Event, GUID_TARGET_DEVICE_REMOVE_COMPLETE)) {
        InterlockedExchange(&s->dead, 1); KeSetEvent(&s->kick, 0, FALSE);
        w.QuadPart = -50000000;
        (void)KeWaitForSingleObject(&s->gone, Executive, KernelMode, FALSE, &w);
    }
    return STATUS_SUCCESS;
}
static VOID SlotThread(PVOID ctx)
{
    SLOT *s = (SLOT *)ctx;
    UNICODE_STRING l; NTSTATUS st; ULONG_PTR need = 0; BTHHFP_DESCRIPTOR2 *d = NULL; ULONG tries = 0;
    LONGLONG fake = 0, retry = 0, quiet = 0; ULONG failed = 0;
    RtlInitUnicodeString(&l, s->link);
    { LARGE_INTEGER w; w.QuadPart = -10000000; (void)KeWaitForSingleObject(&s->kick, Executive, KernelMode, FALSE, &w); }     // let our own device finish starting
    do { st = IoGetDeviceObjectPointer(&l, GENERIC_READ | GENERIC_WRITE, &s->fo, &s->dev); if (NT_SUCCESS(st) || s->dead) break; LARGE_INTEGER w; w.QuadPart = -5000000; KeDelayExecutionThread(KernelMode, FALSE, &w); } while (++tries < 10);
    if (!NT_SUCCESS(st)) { Log("headset %u: cannot open: %x", (ULONG)(s - gSlot), st); s->fo = NULL; goto out; }
    (void)IoRegisterPlugPlayNotification(EventCategoryTargetDeviceChange, 0, s->fo, gDrv, TargetChange, s, &s->note);
    st = Ask(s, IOCTL_BTHHFP_DEVICE_GET_DESCRIPTOR2, NULL, 0, NULL, 0, &need, 5000);
    if (need < sizeof(*d) || need > 0x4000) { Log("description: %x, %u bytes", st, (ULONG)need); goto out; }
    d = (BTHHFP_DESCRIPTOR2 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, need, TAG);
    if (!d) goto out;
    st = Ask(s, IOCTL_BTHHFP_DEVICE_GET_DESCRIPTOR2, NULL, 0, d, (ULONG)need, NULL, 5000);
    if (!NT_SUCCESS(st)) { Log("description: %x", st); goto out; }
    s->box = d->ContainerId; s->inPin = d->InputPinCategory; s->outPin = d->OutputPinCategory; s->volume = d->SupportsVolume;
    // Windows gives a text to look up, "@System32\drivers\bthhfenum.sys,#2;%1 Hands-Free%0 ;(LinkBuds S)": the headset's own name is what stands in the last brackets
    RtlStringCbCopyW(s->name, sizeof(s->name), L"Bluetooth headset");
    if (d->FriendlyName.Buffer && d->FriendlyName.Length) {
        ULONG n = d->FriendlyName.Length / 2, e = n, b, k; const WCHAR *q = d->FriendlyName.Buffer;
        while (e && q[e - 1] != ')') e--;
        for (b = 0; b < n && !(q[b] == ';' && b + 1 < n && q[b + 1] == '('); b++) ;
        if (q[0] != '@') { b = 0; e = n; } else if (b + 2 < e) { b += 2; e--; } else e = b;
        if (e > b) { for (k = 0; k < e - b && k < 63; k++) s->name[k] = q[b + k]; s->name[k] = 0; }
    }
    Log("headset %u: pins %x / %x, volume %d, noise reduction %d", (ULONG)(s - gSlot), s->inPin.Data1, s->outPin.Data1, d->SupportsVolume, d->SupportsNREC);
    if (Reg(L"Wide", 1)) {
        BTHHFP_AUDIO_DEVICE_CAPABILTIES c; BTHHFP_AUDIO_DEVICE_CAPABILTIES_INIT(&c); c.Supports16kHzSampling = TRUE;
        st = Ask(s, IOCTL_BTHHFP_DEVICE_INDICATE_AUDIO_DEVICE_CAPABILITIES, &c, sizeof(c), NULL, 0, NULL, 3000);
        Log("wide band speech offered: %x", st);
    }
    WatchConn(s, TRUE);
    { LARGE_INTEGER w; w.QuadPart = -20000000; if (s->irp) (void)KeWaitForSingleObject(&s->irpEv, Executive, KernelMode, FALSE, &w); }
    if (s->irp && KeReadStateEvent(&s->irpEv)) { s->conn = NT_SUCCESS(s->irp->IoStatus.Status) && s->irpOut; Log("connected: %d (%x)", s->conn, s->irp->IoStatus.Status); IoFreeIrp(s->irp); s->irp = NULL; if (!s->dead) WatchConn(s, FALSE); }
    if (s->dead) goto out;
    st = DevicesUp(s);
    if (!NT_SUCCESS(st)) goto out;
    LogFlush();
    while (!s->dead) {
        PVOID ob[2] = { &s->kick, &s->irpEv }; LARGE_INTEGER t; BOOLEAN on = s->play.busy || s->rec.busy, silent;
        LONGLONG now = Now();
        silent = (s->play.run || s->rec.run) && !(s->open && gUp && now - gLastData < 1000000);
        t.QuadPart = silent ? -MS5 : on || s->open ? -2000000 : -300000000;
        st = KeWaitForMultipleObjects(s->irp ? 2 : 1, ob, WaitAny, Executive, KernelMode, FALSE, &t, NULL);
        LogFlush();
        now = Now();
        if (s->irp && KeReadStateEvent(&s->irpEv)) {
            BOOLEAN ok = NT_SUCCESS(s->irp->IoStatus.Status); LONG was = s->conn;
            if (ok) s->conn = s->irpOut != 0;
            IoFreeIrp(s->irp); s->irp = NULL;
            if (s->conn != was) {
                Log("headset %s", s->conn ? "connected" : "disconnected");
                for (ULONG k = 0; k < 2; k++) if (s->topo[k] && s->topo[k]->ev) s->topo[k]->ev->GenerateEventList((GUID *)&KSEVENTSETID_PinCapsChange, KSEVENT_PINCAPS_JACKINFOCHANGE, TRUE, k ? 0 : 1, FALSE, 0);
            }
            if (ok && !s->dead) WatchConn(s, FALSE);
        }
        on = s->play.busy || s->rec.busy;
        if (on) quiet = now; else failed = 0;
        if (on && !s->open && s->conn && now > retry) {
            if (!LinkOpen(s)) retry = Now() + (failed++ < 6 ? 3000000 : 30000000); else failed = 0;      // refused while music is still being stopped
            fake = Now();
        } else if (s->open && (!on || !s->conn) && now - quiet > 5000000) LinkClose(s);          // half a second later: programs often reopen
        now = Now();
        silent = (s->play.run || s->rec.run) && !(s->open && gUp && now - gLastData < 1000000);
        if (silent) {
            if (now - fake > 40 * MS5 || fake > now) fake = now - MS5;
            while (now - fake >= MS5) { Take(&s->play, NULL, P5); Give(&s->rec, NULL, P5); fake += MS5; }
        } else fake = now;
    }
out:
    InterlockedExchange(&s->dead, 1);
    if (s->fo) LinkClose(s);
    if (s->irp) { IoCancelIrp(s->irp); KeWaitForSingleObject(&s->irpEv, Executive, KernelMode, FALSE, NULL); IoFreeIrp(s->irp); s->irp = NULL; }
    while (s->n) { LARGE_INTEGER w; w.QuadPart = -100000; KeDelayExecutionThread(KernelMode, FALSE, &w); }
    if (s->fo) { ObDereferenceObject(s->fo); s->fo = NULL; }
    KeSetEvent(&s->gone, 0, FALSE);
    DevicesDown(s);
    if (s->note) { IoUnregisterPlugPlayNotificationEx(s->note); s->note = NULL; }
    if (d) ExFreePoolWithTag(d, TAG);
    Log("headset %u is gone", (ULONG)(s - gSlot)); LogFlush();
    InterlockedExchange(&s->used, 0);
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static KSPIN_LOCK gSlotLock;
static volatile LONG gStopping;
static NTSTATUS NTAPI HeadsetChange(PVOID n, PVOID)
{
    DEVICE_INTERFACE_CHANGE_NOTIFICATION *c = (DEVICE_INTERFACE_CHANGE_NOTIFICATION *)n;
    ULONG k; HANDLE h; WCHAR low[320];
    if (!c->SymbolicLinkName || c->SymbolicLinkName->Length >= sizeof(low) - 2) return STATUS_SUCCESS;
    RtlZeroMemory(low, sizeof(low)); RtlCopyMemory(low, c->SymbolicLinkName->Buffer, c->SymbolicLinkName->Length);
    if (IsEqualGUID(c->Event, GUID_DEVICE_INTERFACE_REMOVAL)) {
        UNICODE_STRING a; RtlInitUnicodeString(&a, low);
        for (k = 0; k < SLOTS; k++) if (gSlot[k].used) { UNICODE_STRING b; RtlInitUnicodeString(&b, gSlot[k].link); if (RtlEqualUnicodeString(&a, &b, TRUE)) { InterlockedExchange(&gSlot[k].dead, 1); KeSetEvent(&gSlot[k].kick, 0, FALSE); } }
        return STATUS_SUCCESS;
    }
    if (!IsEqualGUID(c->Event, GUID_DEVICE_INTERFACE_ARRIVAL) || gStopping) return STATUS_SUCCESS;
    for (k = 0; low[k]; k++) if (low[k] >= 'A' && low[k] <= 'Z') low[k] += 32;
    if (!wcsstr(low, L"{0000111e-") && !wcsstr(low, L"{00001108-")) return STATUS_SUCCESS;     // headsets; a phone (111f) would use us as its headset
    for (k = 0; k < SLOTS; k++) if (!InterlockedCompareExchange(&gSlot[k].used, 1, 0)) {
        SLOT *s = &gSlot[k];
        if (s->thread) { KeWaitForSingleObject(s->thread, Executive, KernelMode, FALSE, NULL); ObDereferenceObject(s->thread); s->thread = NULL; }
        s->dead = s->conn = 0; s->open = FALSE; s->n = 0; s->irp = NULL;
        RtlZeroMemory(s->link, sizeof(s->link)); RtlCopyMemory(s->link, c->SymbolicLinkName->Buffer, c->SymbolicLinkName->Length);
        KeInitializeEvent(&s->kick, SynchronizationEvent, FALSE); KeInitializeEvent(&s->gone, NotificationEvent, FALSE); KeInitializeEvent(&s->irpEv, NotificationEvent, FALSE);
        if (!NT_SUCCESS(PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, SlotThread, s))) { s->used = 0; break; }
        ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, NULL, KernelMode, &s->thread, NULL); ZwClose(h);
        break;
    }
    return STATUS_SUCCESS;
}

/* ---------- start and end ---------- */
static PVOID gNote;
static void AllDown(void)
{
    ULONG k;
    InterlockedExchange(&gStopping, 1);
    if (gNote) { IoUnregisterPlugPlayNotificationEx(gNote); gNote = NULL; }
    for (k = 0; k < SLOTS; k++) if (gSlot[k].thread) {
        InterlockedExchange(&gSlot[k].dead, 1); KeSetEvent(&gSlot[k].kick, 0, FALSE);
        KeWaitForSingleObject(gSlot[k].thread, Executive, KernelMode, FALSE, NULL); ObDereferenceObject(gSlot[k].thread); gSlot[k].thread = NULL;
    }
}
static NTSTATUS StartDevice(PDEVICE_OBJECT d, PIRP, PRESOURCELIST r)
{
    NTSTATUS st;
    if (gRes) gRes->Release();
    gRes = r; if (r) r->AddRef();
    gFdo = d; InterlockedExchange(&gStopping, 0); gMerge = Reg(L"Merge", 1); gTrace = Reg(L"Trace", 0);
    st = IoRegisterPlugPlayNotification(EventCategoryDeviceInterfaceChange, PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES, (PVOID)&GUID_DEVINTERFACE_BLUETOOTH_HFP_SCO_HCIBYPASS, gDrv, HeadsetChange, NULL, &gNote);
    Log("waiting for headsets: %x", st); LogFlush();
    return st;
}
static PDRIVER_DISPATCH gPcPnp;
static NTSTATUS NTAPI Pnp(PDEVICE_OBJECT d, PIRP irp)
{
    UCHAR m = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    if (d == gFdo && (m == IRP_MN_REMOVE_DEVICE || m == IRP_MN_SURPRISE_REMOVAL || m == IRP_MN_STOP_DEVICE)) { AllDown(); if (m == IRP_MN_REMOVE_DEVICE) { gFdo = NULL; if (gRes) { gRes->Release(); gRes = NULL; } } }
    return gPcPnp(d, irp);
}
extern "C" DRIVER_ADD_DEVICE AddDevice;
NTSTATUS AddDevice(PDRIVER_OBJECT drv, PDEVICE_OBJECT pdo) { return PcAddAdapterDevice(drv, pdo, StartDevice, 4 * SLOTS, 0); }
static PDRIVER_UNLOAD gPcUnload;
static VOID Unload(PDRIVER_OBJECT d)
{
    AllDown();
    if (gCbReg) ExUnregisterCallback(gCbReg);
    if (gCb) ObDereferenceObject(gCb);
    Log("unloaded"); LogFlush();
    if (gPcUnload) gPcUnload(d);
}
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING r)
{
    OBJECT_ATTRIBUTES oa; UNICODE_STRING cn; NTSTATUS st; ULONG k;
    gDrv = d;
    KeInitializeSpinLock(&gLinkLock); KeInitializeSpinLock(&gSlotLock);
    for (k = 0; k < SLOTS; k++) { KeInitializeSpinLock(&gSlot[k].play.lock); KeInitializeSpinLock(&gSlot[k].rec.lock); KeInitializeEvent(&gSlot[k].kick, SynchronizationEvent, FALSE); }
    Log("nxhfp " VER);
    LinkReset();
    st = PcInitializeAdapterDriver(d, r, AddDevice);
    if (!NT_SUCCESS(st)) return st;
    RtlInitUnicodeString(&cn, NXSCO_CALLBACK);
    InitializeObjectAttributes(&oa, &cn, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT, NULL, NULL);
    st = ExCreateCallback(&gCb, &oa, TRUE, TRUE);
    if (NT_SUCCESS(st)) gCbReg = ExRegisterCallback(gCb, ScoCallback, NULL); else gCb = NULL;
    Log("way to the Bluetooth driver: %x", st);
    gPcPnp = d->MajorFunction[IRP_MJ_PNP]; d->MajorFunction[IRP_MJ_PNP] = Pnp;
    gPcUnload = d->DriverUnload; d->DriverUnload = Unload;
    return STATUS_SUCCESS;
}
extern "C" void *volatile NxRelocAnchor = (void *)DriverEntry;
