// nxaudio: Windows sound for the NX789J speakers and its microphone (PortCls WaveRT). Windows writes into an ordinary cyclic buffer; every 10 ms the ADSP
// hands back a finished piece of our own ring, and we refill it from that buffer (high-pass, boost, limiter) and queue it again.
// The amplifiers' own volume stays at a fixed limit (Att) because Android's speaker protection does not run here.
// Parameters (Services\nxaudio\Parameters): Att (1/8 dB, 112 = -14 dB, not below 64), Boost (tenths, 20 = x2),
// MicVol (dB, 24), MicGain (codec, 1.5 dB steps, 12). Log: C:\Windows\Temp\nxaudio.log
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
#define LOG_FILE L"nxaudio.log"
extern "C" {
#include "hw.inc"
#include "mic.inc"
int _fltused = 1;
int _purecall(void) { return 0; }
}
#define VER "0.3.1"
extern "C" {
#include "tone.inc"
}
#define Q_PIECES 5
#define FRAMES 480                              // 10 ms
#define PIECE (FRAMES * 8)
#define TAG 'uAXN'
#define MS10 100000LL                           // in 100 ns

static ULONG Reg(PCWSTR name, ULONG def)
{
    RTL_QUERY_REGISTRY_TABLE q[2] = { };
    ULONG v = def;
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)name; q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD; q[0].DefaultData = &def; q[0].DefaultLength = 4;
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxaudio\\Parameters", q, NULL, NULL);
    return v;
}
static LONGLONG Now(void) { ULONG64 q; return (LONGLONG)KeQueryInterruptTimePrecise(&q); }

/* ---------- the running stream, seen from the hardware side ---------- */
struct SIDE {
    KSPIN_LOCK lock;
    UCHAR *buf;                                 // NULL = no stream
    ULONG size, frame, bits, notes;             // bytes, bytes per frame, 16 or 32, notifications per turn
    ULONGLONG pos, last;                        // bytes taken since the start; where the last piece began
    LONGLONG at;                                // when the last piece was taken
    BOOLEAN run;
    PKEVENT ev[8];
};
static SIDE gS, gR;                             // playing; recording
static double gHx[2][2], gHy[2][2], gEnv;
static double gBoost = 2.0;
static BOOLEAN gTone = TRUE;                     // 0: the plain sound of 0.1
static volatile LONG gMade, gEmpty;
static BOOLEAN gToneUsed = TRUE;

// 10 ms of sound for the speakers; silence while nothing plays. IRQL <= DISPATCH
static void Take(LONG *out)
{
    static const double B0 = 0.9834772033538365, B1 = -1.966954406707673, A1 = -1.9666813852634852, A2 = 0.9672274281518606;    // high-pass, 180 Hz
    KIRQL irql;
    ULONG i, c, k;
    KeAcquireSpinLock(&gS.lock, &irql);
    if (gS.run && gS.buf) {
        ULONG o = (ULONG)(gS.pos % gS.size), step = gS.notes ? gS.size / gS.notes : 0;
        ULONGLONG was = gS.pos;
        for (i = 0; i < FRAMES; i++) {
            double y[2], m = 0, g;
            for (c = 0; c < 2; c++) {
                double v, x = gS.bits == 16 ? ((SHORT *)(gS.buf + o))[c] / 32768.0 : ((LONG *)(gS.buf + o))[c] / 2147483648.0;
                if (gTone) { y[c] = x; continue; }
                v = B0 * x + B1 * gHx[c][0] + B0 * gHx[c][1] - A1 * gHy[c][0] - A2 * gHy[c][1];
                gHx[c][1] = gHx[c][0]; gHx[c][0] = x; gHy[c][1] = gHy[c][0]; gHy[c][0] = v;
                y[c] = v * gBoost;
                if (y[c] > m) m = y[c]; else if (-y[c] > m) m = -y[c];
            }
            if (gTone) { Tone(y, gBoost); m = 0; }
            gEnv = m > gEnv ? m : gEnv * 0.99985;               // falls back over about 0.15 s
            g = gEnv > 0.98 ? 0.98 / gEnv : 1.0;
            for (c = 0; c < 2; c++) if (out) out[2 * i + c] = (LONG)(y[c] * g * 2147483000.0);
            o += gS.frame; if (o >= gS.size) o = 0;
        }
        gS.last = was; gS.pos = was + FRAMES * gS.frame; gS.at = Now();
        if (step && gS.pos / step != was / step) for (k = 0; k < 8; k++) if (gS.ev[k]) KeSetEvent(gS.ev[k], 0, FALSE);
        gMade++; gToneUsed = gTone;
    } else {
        if (out) RtlZeroMemory(out, PIECE);
        gHx[0][0] = gHx[0][1] = gHx[1][0] = gHx[1][1] = gHy[0][0] = gHy[0][1] = gHy[1][0] = gHy[1][1] = gEnv = 0;
        if (gToneUsed) { ToneReset(); gToneUsed = FALSE; }
        gEmpty++;
    }
    KeReleaseSpinLock(&gS.lock, irql);
}

// a piece from the microphone (NULL = silence) for whoever records. IRQL <= DISPATCH
#define R_FRAMES 240                            // 5 ms, what the sound processor hands over at a time
#define R_PIECES 8
#define R_SLOT 0x1000
#define MS5 50000LL
static void Give(const SHORT *in, ULONG n)
{
    KIRQL irql;
    ULONG i, k;
    KeAcquireSpinLock(&gR.lock, &irql);
    if (gR.run && gR.buf) {
        ULONG o = (ULONG)(gR.pos % gR.size), step = gR.notes ? gR.size / gR.notes : 0;
        ULONGLONG was = gR.pos;
        for (i = 0; i < n; i++) {
            SHORT v = in ? in[i] : 0;
            if (gR.bits == 16) *(SHORT *)(gR.buf + o) = v; else *(LONG *)(gR.buf + o) = (LONG)v << 16;
            o += gR.frame; if (o >= gR.size) o = 0;
        }
        gR.last = was; gR.pos = was + n * gR.frame; gR.at = Now();
        if (step && gR.pos / step != was / step) for (k = 0; k < 8; k++) if (gR.ev[k]) KeSetEvent(gR.ev[k], 0, FALSE);
    }
    KeReleaseSpinLock(&gR.lock, irql);
}

/* ---------- the hardware thread ---------- */
static KEVENT gKick;
static volatile LONG gEnd;
static PVOID gThread;
static LONG *gRing;                             // Q_PIECES pieces, uncached
static ULONGLONG gRingPa;
static BOOLEAN gHwOn, gAmpsUp, gAmpLoaded, gPlayFast, gMicOn;
static volatile LONG gLive;                     // 1: pieces come back and are refilled; 2: from the stream
static volatile LONGLONG gLastDone;
static volatile LONG gBad, gLate;
static volatile LONGLONG gGap;
static void Done(ULONG token, ULONG status)
{
    ULONG n = token % Q_PIECES;
    LONGLONG now = Now(), d = now - gLastDone;
    gLastDone = now;
    if (d > gGap) gGap = d;
    if (d > MS10 * (Q_PIECES - 1)) gLate++;                      // the ring may have run dry
    if (status) gBad++;
    if (!gLive) return;
    if (gLive == 2) Take(gRing + n * FRAMES * 2); else RtlZeroMemory(gRing + n * FRAMES * 2, PIECE);
    KeMemoryBarrier();
    ShmPlay(gRingPa + PIECE * n, PIECE, token + Q_PIECES);
}
static void HwStop(void)
{
    ULONG i;
    if (gLive) MsWait(10 * Q_PIECES);                           // let the last pieces out
    if (gAmpsUp) for (i = 0; i < 2; i++) AmpOff(i);
    gAmpsUp = FALSE; gLive = 0;
    if (gHwOn) {
        if (gPlayFast) { FastVote(FALSE); gPlayFast = FALSE; }
        GraphOp(3, "stop"); gOnDone = NULL;
        if (gMapH) ShmUnmap();
        GraphOp(4, "close");
        PinSet(126, 1); PinSet(128, 1); PinSet(129, 1);
        PrmClk(0); CoreVote(FALSE);
    }
    gHwOn = FALSE;
}
static BOOLEAN HwStart(void)
{
    ULONG st = 0, i, att;
    LONGLONG t0 = Now();
    const char *at = "link";
    if (!GprUp() || SpfState() != 1) { Log("the sound processor is not ready"); return FALSE; }
    if (!I2cUp()) return FALSE;
    if (!gAmpLoaded) {
        if (!AmpFile(L"\\SystemRoot\\System32\\drivers\\aw882xx_acf.bin")) return FALSE;
        gAmpLoaded = AmpInit(0) & AmpInit(1);
    }
    if (!gMicOn && !SmmuAdsp(TRUE)) { Log("no smmu entry"); return FALSE; }
    gTone = Reg(L"Tone", 1) != 0;
    // 48 = -6 dB: 6 V at the most, held down by Tone(). Without it there is no protection against bass, so stay at -14 dB
    att = gTone ? max(Reg(L"Loud", 48), 48u) : 112;
    gBoost = min(max(Reg(L"Boost", 20), 5u), 40u) / 10.0;
    RtlZeroMemory(gRing, PIECE * Q_PIECES);
    CoreVote(TRUE); PrmClk(RATE * 64);
    PinSet(126, 0xC4); PinSet(128, 0xC4); PinSet(129, 0xC4);
    gHwOn = TRUE; gMapH = 0; gBad = gLate = 0;
    at = "open"; if ((st = GraphOpen()) != 0) goto bad;
    at = "formats"; if ((st = GraphFormats(32)) != 0) goto bad;
    at = "map"; if ((st = ShmMap(gRingPa, (PIECE * Q_PIECES + 0xFFF) & ~0xFFFu)) != 0) goto bad;
    at = "prepare"; if ((st = GraphOp(1, at)) != 0) goto bad;
    at = "start"; if ((st = GraphOp(2, at)) != 0) goto bad;
    gOnDone = Done; gLastDone = Now(); gGap = 0; gLive = 1;
    FastVote(TRUE); gPlayFast = TRUE;
    for (i = 0; i < Q_PIECES; i++) ShmPlay(gRingPa + PIECE * i, PIECE, i);
    MsWait(25);
    for (i = 0; i < 2; i++) gAmpsUp |= AmpOn(i, att);
    if (!gAmpsUp) { gAmpLoaded = FALSE; at = "amplifiers"; goto bad; }
    gLive = 2;
    Log("on after %u ms", (ULONG)((Now() - t0) / 10000));
    return TRUE;
bad:
    Log("could not start: %s, %x", at, st);
    HwStop();
    return FALSE;
}
/* ---------- microphone ---------- */
static UCHAR *gRec;                             // R_PIECES pieces, R_SLOT apart, uncached
static ULONGLONG gRecPa;
static volatile LONG gRecLive, gRecN, gRecBad;
static volatile LONGLONG gRecLast, gRecGap;
static ULONG gMicStage;                         // 1 graph open, 2 mapped, 4 running, 8 fast link, 16 codec, 32 decimator, 64 bus stream
static ULONG gSettle;
static LONGLONG gMicAt;
static void RecDone(ULONG token, ULONG status, ULONG bytes)
{
    ULONG n = token % R_PIECES;
    LONGLONG now = Now(), d = now - gRecLast;
    gRecLast = now; gRecN++;
    if (d > gRecGap) gRecGap = d;
    if (!gRecLive) return;
    if (status || bytes > R_FRAMES * 2) { if (++gRecBad > 100) return; }
    else Give((SHORT *)(gRec + R_SLOT * n), bytes / 2);
    ShmRec(gRecPa + R_SLOT * n, R_FRAMES * 2, token + R_PIECES);
}
static void MicStop(void)
{
    BOOLEAN was = gMicOn;
    gRecLive = 0;
    if (gMicStage & 8) FastVote(FALSE);
    if (gMicStage & 4) GraphOpS(SG_CAP, 3, "stop recording");
    if (gMicStage & 2) ShmUnmapH(&gRecMapH);
    if (gMicStage & 1) GraphOpS(SG_CAP, 4, "close recording");
    gOnRead = NULL;
    if (gMicStage & 32) MicDec(FALSE, 0);
    if (gMicStage & 64) MicStreamOnBus(FALSE);
    if (gMicStage & 16) MicAnalogOff();
    MicDown();                                  // clocks and both supplies off
    gMicStage = 0; gMicOn = FALSE;
    if (was) Log("microphone off: %d pieces, %d wrong, longest wait %u ms", gRecN, gRecBad, (ULONG)(gRecGap / 10000));
}
static BOOLEAN MicStart(void)
{
    ULONG st = 0, i;
    LONGLONG t0 = Now();
    const char *at = "bus";
    if (!GprUp() || SpfState() != 1) { Log("the sound processor is not ready"); return FALSE; }
    if (!gHwOn && !SmmuAdsp(TRUE)) { Log("no smmu entry"); return FALSE; }
    if (!MicBus()) goto bad;
    at = "codec"; gMicStage |= 16; if (!MicAnalog(min(Reg(L"MicGain", 12), 20u))) goto bad;
    gMicStage |= 64; MicStreamOnBus(TRUE);
    gMicStage |= 32; MicDec(TRUE, (LONG)min(Reg(L"MicVol", 24), 30u));
    at = "graph"; gMicStage |= 1; if ((st = RecOpen()) != 0) goto bad;
    at = "map"; gRecMapH = 0; if ((st = ShmMapH(&gRecMapH, gRecPa, R_SLOT * R_PIECES)) != 0) goto bad;
    gMicStage |= 2;
    at = "prepare"; if ((st = GraphOpS(SG_CAP, 1, at)) != 0) goto bad;
    gRecN = gRecBad = 0; gRecGap = 0; gRecLast = Now(); gRecLive = 1; gOnRead = RecDone;
    at = "start"; if ((st = GraphOpS(SG_CAP, 2, at)) != 0) goto bad;
    gMicStage |= 4 | 8; FastVote(TRUE);
    for (i = 0; i < R_PIECES; i++) ShmRec(gRecPa + R_SLOT * i, R_FRAMES * 2, i);
    gRecLast = gMicAt = Now(); gSettle = 2; gMicOn = TRUE;
    Log("microphone on after %u ms", (ULONG)((Now() - t0) / 10000));
    return TRUE;
bad:
    Log("could not start the microphone: %s, %x", at, st);
    MicStop();
    return FALSE;
}
static VOID Worker(PVOID ctx)
{
    LONGLONG idle = 0, retry = 0, fake = 0, now, rIdle = 0, rRetry = 0, rFake = 0;
    LARGE_INTEGER t;
    UNREFERENCED_PARAMETER(ctx);
    while (!gEnd) {
        BOOLEAN want;
        t.QuadPart = (gS.run && !gHwOn) || (gR.run && !gMicOn) ? -50000 : gMicOn && gSettle ? -300000 : gHwOn || gMicOn ? -2000000 : -20000000;
        KeWaitForSingleObject(&gKick, Executive, KernelMode, FALSE, &t);
        now = Now();
        LogFlush();
        if (gS.run) idle = now;
        want = !gEnd && (gS.run || (gHwOn && now - idle < 80000000));       // 8 s after the last sound
        if (want && !gHwOn && now > retry) {
            if (!HwStart()) { retry = Now() + 100000000; Log("next try in 10 s"); }
            fake = Now(); LogFlush();
        } else if (gHwOn && (!want || Now() - gLastDone > 5000000 || !gLink.Up)) {
            if (want) Log("the sound processor stopped answering");
            Log("off: %d pieces, %d silent, %d wrong, %d late, longest wait %u ms", gMade, gEmpty, gBad, gLate, (ULONG)(gGap / 10000));
            HwStop(); gMade = gEmpty = 0; LogFlush();
        }
        now = Now();
        if (gR.run) rIdle = now;
        want = !gEnd && (gR.run || (gMicOn && now - rIdle < 10000000));      // 1 s after the last recording
        if (want && !gMicOn && now > rRetry) {
            if (!MicStart()) { rRetry = Now() + 100000000; Log("next try in 10 s"); }
            rFake = Now(); LogFlush();
        } else if (gMicOn && (!want || now - gRecLast > 5000000 || !gLink.Up)) {
            if (want) Log("the sound processor stopped recording");
            MicStop(); LogFlush();
        } else if (gMicOn && gSettle == 2 && now - gMicAt > 1000000) { MicUnmute(); gSettle = 1; }
        else if (gMicOn && gSettle == 1 && now - gMicAt > 3000000) { MicSettled(); gSettle = 0; }
        if (gR.run && !gMicOn) while (Now() - rFake >= MS5) { if (Now() - rFake > 50 * MS5) rFake = Now() - MS5; Give(NULL, R_FRAMES); rFake += MS5; }
        if (gS.run && !gHwOn) while (Now() - fake >= MS10) { if (Now() - fake > 50 * MS10) fake = Now() - MS10; Take(NULL); fake += MS10; }   // no hardware: keep the clock going so that programs do not hang
    }
    MicStop(); HwStop(); MicUnmap(); LogFlush();
    PsTerminateSystemThread(STATUS_SUCCESS);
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

static KSDATARANGE_AUDIO kWave[2] = {
    { { sizeof(KSDATARANGE_AUDIO), 0, 0, 0, { STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO) }, { STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM) }, { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX) } }, 2, 32, 32, RATE, RATE },
    { { sizeof(KSDATARANGE_AUDIO), 0, 0, 0, { STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO) }, { STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM) }, { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX) } }, 2, 16, 16, RATE, RATE } };
static KSDATARANGE_AUDIO kMic[1] = {
    { { sizeof(KSDATARANGE_AUDIO), 0, 0, 0, { STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO) }, { STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM) }, { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX) } }, 1, 16, 16, RATE, RATE } };
static PKSDATARANGE kMicP[1] = { (PKSDATARANGE)&kMic[0] };
static PKSDATARANGE kWaveP[2] = { (PKSDATARANGE)&kWave[0], (PKSDATARANGE)&kWave[1] };
static KSDATARANGE kBridge[1] = { { sizeof(KSDATARANGE), 0, 0, 0, { STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO) }, { STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG) }, { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE) } } };
static PKSDATARANGE kBridgeP[1] = { &kBridge[0] };
static const PCPIN_DESCRIPTOR kWavePins[2] = {
    { 1, 1, 0, NULL, { 0, NULL, 0, NULL, 2, kWaveP, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_SINK, &KSCATEGORY_AUDIO, NULL, { 0 } } },
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, NULL, { 0 } } } };
static const PCPIN_DESCRIPTOR kTopoPins[2] = {
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, NULL, { 0 } } },
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE, &KSNODETYPE_SPEAKER, NULL, { 0 } } } };
static const PCNODE_DESCRIPTOR kWaveNodes[1] = { { 0, NULL, &KSNODETYPE_DAC, NULL } };
static const PCCONNECTION_DESCRIPTOR kWaveConn[2] = { { PCFILTER_NODE, 0, 0, 1 }, { 0, 0, PCFILTER_NODE, 1 } };
static const PCCONNECTION_DESCRIPTOR kTopoConn[1] = { { PCFILTER_NODE, 0, PCFILTER_NODE, 1 } };
static PCFILTER_DESCRIPTOR kWaveF = { 0, NULL, sizeof(PCPIN_DESCRIPTOR), 2, kWavePins, sizeof(PCNODE_DESCRIPTOR), 1, kWaveNodes, 2, kWaveConn, 0, NULL };
static PCFILTER_DESCRIPTOR kTopoF = { 0, NULL, sizeof(PCPIN_DESCRIPTOR), 2, kTopoPins, sizeof(PCNODE_DESCRIPTOR), 0, NULL, 1, kTopoConn, 0, NULL };

// the microphone's pair: Windows' pin is 0 again, 1 is the side towards the microphone
static const PCPIN_DESCRIPTOR kMicPins[2] = {
    { 1, 1, 0, NULL, { 0, NULL, 0, NULL, 1, kMicP, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_SINK, &KSCATEGORY_AUDIO, NULL, { 0 } } },
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, NULL, { 0 } } } };
static const PCPIN_DESCRIPTOR kMicTopoPins[2] = {
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE, &KSNODETYPE_MICROPHONE, NULL, { 0 } } },
    { 0, 0, 0, NULL, { 0, NULL, 0, NULL, 1, kBridgeP, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, NULL, { 0 } } } };
static const PCNODE_DESCRIPTOR kMicNodes[1] = { { 0, NULL, &KSNODETYPE_ADC, NULL } };
static const PCCONNECTION_DESCRIPTOR kMicConn[2] = { { PCFILTER_NODE, 1, 0, 1 }, { 0, 0, PCFILTER_NODE, 0 } };
static PCFILTER_DESCRIPTOR kMicF = { 0, NULL, sizeof(PCPIN_DESCRIPTOR), 2, kMicPins, sizeof(PCNODE_DESCRIPTOR), 1, kMicNodes, 2, kMicConn, 0, NULL };
static PCFILTER_DESCRIPTOR kMicTopoF = { 0, NULL, sizeof(PCPIN_DESCRIPTOR), 2, kMicTopoPins, sizeof(PCNODE_DESCRIPTOR), 0, NULL, 1, kTopoConn, 0, NULL };

class Stream : public IMiniportWaveRTStreamNotification {
public:
    UNKNOWN_BODY
    IMP_IMiniportWaveRTStream;
    IMP_IMiniportWaveRTStreamNotification;
    PPORTWAVERTSTREAM port = NULL;
    SIDE *sd = &gS;
    ULONG frame = 0, bits = 0;
    PVOID va = NULL;
    void Set(void) { KIRQL i; KeAcquireSpinLock(&sd->lock, &i); sd->run = FALSE; sd->buf = NULL; RtlZeroMemory(sd->ev, sizeof(sd->ev)); sd->pos = sd->last = 0; KeReleaseSpinLock(&sd->lock, i); }
    virtual ~Stream() { Set(); if (port) port->Release(); }
};
STDMETHODIMP_(NTSTATUS) Stream::QueryInterface(REFIID iid, PVOID *o)
{
    if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_IMiniportWaveRTStream) || IsEqualGUID(iid, IID_IMiniportWaveRTStreamNotification)) { *o = (IMiniportWaveRTStreamNotification *)this; AddRef(); return STATUS_SUCCESS; }
    *o = NULL; return STATUS_INVALID_PARAMETER;
}
static BOOLEAN Format(PKSDATAFORMAT f, BOOLEAN mic, ULONG *bits, ULONG *frame)
{
    WAVEFORMATEX *w = &((KSDATAFORMAT_WAVEFORMATEX *)f)->WaveFormatEx;
    if (f->FormatSize < sizeof(KSDATAFORMAT_WAVEFORMATEX) || !IsEqualGUID(f->Specifier, KSDATAFORMAT_SPECIFIER_WAVEFORMATEX)) return FALSE;
    if (w->nChannels != (mic ? 1 : 2) || w->nSamplesPerSec != RATE || (w->wBitsPerSample != 16 && (mic || w->wBitsPerSample != 32)) || w->nBlockAlign != w->nChannels * w->wBitsPerSample / 8) return FALSE;
    if (w->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        if (f->FormatSize < sizeof(KSDATAFORMAT) + sizeof(WAVEFORMATEXTENSIBLE) || !IsEqualGUID(((WAVEFORMATEXTENSIBLE *)w)->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) return FALSE;
    } else if (w->wFormatTag != WAVE_FORMAT_PCM) return FALSE;
    *bits = w->wBitsPerSample; *frame = w->nBlockAlign;
    return TRUE;
}
STDMETHODIMP_(NTSTATUS) Stream::SetFormat(PKSDATAFORMAT) { return STATUS_INVALID_DEVICE_REQUEST; }
STDMETHODIMP_(NTSTATUS) Stream::SetState(KSSTATE s)
{
    KIRQL i;
    KeAcquireSpinLock(&sd->lock, &i);
    if (s == KSSTATE_RUN && sd->buf) { sd->last = sd->pos; sd->at = Now(); sd->run = TRUE; }
    else { sd->run = FALSE; sd->last = sd->pos; if (s == KSSTATE_STOP) sd->pos = sd->last = 0; }
    KeReleaseSpinLock(&sd->lock, i);
    if (s == KSSTATE_RUN) KeSetEvent(&gKick, 0, FALSE);
    return STATUS_SUCCESS;
}
STDMETHODIMP_(NTSTATUS) Stream::GetPosition(PKSAUDIO_POSITION p)
{
    KIRQL i;
    ULONGLONG at;
    KeAcquireSpinLock(&sd->lock, &i);
    at = sd->pos;
    if (sd->run && sd->pos > sd->last) {
        ULONGLONG f = (ULONGLONG)(max(Now() - sd->at, 0LL)) * RATE / 10000000;
        at = min(sd->last + f * sd->frame, sd->pos);
    }
    p->PlayOffset = sd->size ? at % sd->size : 0; p->WriteOffset = sd->size ? sd->pos % sd->size : 0;
    KeReleaseSpinLock(&sd->lock, i);
    return STATUS_SUCCESS;
}
STDMETHODIMP_(NTSTATUS) Stream::AllocateBufferWithNotification(ULONG n, ULONG want, PMDL *mdl, ULONG *size, ULONG *off, MEMORY_CACHING_TYPE *ct)
{
    PHYSICAL_ADDRESS hi;
    ULONG unit = frame * max(n, 1u), sz;
    PMDL m;
    KIRQL i;
    if (want < unit || want > 0x400000 || n > 2) return STATUS_INVALID_PARAMETER;
    sz = max(want, 2u * FRAMES * frame);
    sz = (sz + unit - 1) / unit * unit;
    hi.QuadPart = -1;
    m = port->AllocatePagesForMdl(hi, (sz + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1));
    if (!m) return STATUS_INSUFFICIENT_RESOURCES;
    va = port->MapAllocatedPages(m, MmCached);
    if (!va) { port->FreePagesFromMdl(m); return STATUS_INSUFFICIENT_RESOURCES; }
    RtlZeroMemory(va, sz);
    KeAcquireSpinLock(&sd->lock, &i);
    sd->buf = (UCHAR *)va; sd->size = sz; sd->frame = frame; sd->bits = bits; sd->notes = n; sd->pos = sd->last = 0; sd->run = FALSE;
    KeReleaseSpinLock(&sd->lock, i);
    *mdl = m; *size = sz; *off = 0; *ct = MmCached;
    return STATUS_SUCCESS;
}
STDMETHODIMP_(VOID) Stream::FreeBufferWithNotification(PMDL m, ULONG)
{
    KIRQL i;
    KeAcquireSpinLock(&sd->lock, &i); sd->run = FALSE; sd->buf = NULL; KeReleaseSpinLock(&sd->lock, i);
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
STDMETHODIMP_(VOID) Stream::GetHWLatency(KSRTAUDIO_HWLATENCY *l) { if (sd == &gR) { l->FifoSize = R_FRAMES * frame; l->ChipsetDelay = 0; l->CodecDelay = 10000; return; } l->FifoSize = Reg(L"Fifo", FRAMES) * frame; l->ChipsetDelay = 0; l->CodecDelay = 1000 * Reg(L"Delay", 400); }
STDMETHODIMP_(NTSTATUS) Stream::GetPositionRegister(KSRTAUDIO_HWREGISTER *) { return STATUS_NOT_IMPLEMENTED; }
STDMETHODIMP_(NTSTATUS) Stream::GetClockRegister(KSRTAUDIO_HWREGISTER *) { return STATUS_NOT_IMPLEMENTED; }

class Wave : public IMiniportWaveRT {
public:
    UNKNOWN_BODY
    IMP_IMiniportWaveRT;
    BOOLEAN mic = FALSE;
    virtual ~Wave() { }
};
STDMETHODIMP_(NTSTATUS) Wave::QueryInterface(REFIID iid, PVOID *o)
{
    if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_IMiniport) || IsEqualGUID(iid, IID_IMiniportWaveRT)) { *o = (IMiniportWaveRT *)this; AddRef(); return STATUS_SUCCESS; }
    *o = NULL; return STATUS_INVALID_PARAMETER;
}
STDMETHODIMP_(NTSTATUS) Wave::GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = mic ? &kMicF : &kWaveF; return STATUS_SUCCESS; }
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
    ULONG bits, frame;
    Stream *s;
    *out = NULL;
    if (pin != 0 || capture != mic) return STATUS_INVALID_PARAMETER;
    if (!Format(f, mic, &bits, &frame)) { WAVEFORMATEX *w = &((KSDATAFORMAT_WAVEFORMATEX *)f)->WaveFormatEx; Log("format refused: tag %x, %u ch, %u Hz, %u bit", w->wFormatTag, w->nChannels, w->nSamplesPerSec, w->wBitsPerSample); return STATUS_NO_MATCH; }
    s = new (POOL_FLAG_NON_PAGED) Stream;
    if (!s) return STATUS_INSUFFICIENT_RESOURCES;
    s->sd = mic ? &gR : &gS; s->bits = bits; s->frame = frame; s->port = port; port->AddRef();
    *out = s;
    Log("%s: %u bit, tag %x", mic ? "recording" : "stream", bits, ((KSDATAFORMAT_WAVEFORMATEX *)f)->WaveFormatEx.wFormatTag);
    return STATUS_SUCCESS;
}

class Topo : public IMiniportTopology {
public:
    UNKNOWN_BODY
    IMP_IMiniportTopology;
    BOOLEAN mic = FALSE;
    virtual ~Topo() { }
};
STDMETHODIMP_(NTSTATUS) Topo::QueryInterface(REFIID iid, PVOID *o)
{
    if (IsEqualGUID(iid, IID_IUnknown) || IsEqualGUID(iid, IID_IMiniport) || IsEqualGUID(iid, IID_IMiniportTopology)) { *o = (IMiniportTopology *)this; AddRef(); return STATUS_SUCCESS; }
    *o = NULL; return STATUS_INVALID_PARAMETER;
}
STDMETHODIMP_(NTSTATUS) Topo::GetDescription(PPCFILTER_DESCRIPTOR *d) { *d = mic ? &kMicTopoF : &kTopoF; return STATUS_SUCCESS; }
STDMETHODIMP_(NTSTATUS) Topo::DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG) { return STATUS_NOT_IMPLEMENTED; }
STDMETHODIMP_(NTSTATUS) Topo::Init(PUNKNOWN, PRESOURCELIST, PPORTTOPOLOGY) { return STATUS_SUCCESS; }

/* ---------- start and end ---------- */
static NTSTATUS Sub(PDEVICE_OBJECT d, PIRP irp, REFGUID portClass, PUNKNOWN mini, PRESOURCELIST r, PCWSTR name, PUNKNOWN *out)
{
    PPORT port = NULL;
    NTSTATUS st = PcNewPort(&port, portClass);
    if (NT_SUCCESS(st)) st = port->Init(d, irp, mini, NULL, r);
    if (NT_SUCCESS(st)) st = PcRegisterSubdevice(d, (PWSTR)name, port);
    if (NT_SUCCESS(st)) *out = port; else if (port) port->Release();
    Log("%S: %x", name, st);
    return st;
}
static NTSTATUS StartDevice(PDEVICE_OBJECT d, PIRP irp, PRESOURCELIST r)
{
    PUNKNOWN w = NULL, t = NULL;
    Wave *wm = new (POOL_FLAG_NON_PAGED) Wave;
    Topo *tm = new (POOL_FLAG_NON_PAGED) Topo;
    NTSTATUS st = wm && tm ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(st)) st = Sub(d, irp, CLSID_PortTopology, tm, r, L"Topology", &t);
    if (NT_SUCCESS(st)) st = Sub(d, irp, CLSID_PortWaveRT, wm, r, L"Wave", &w);
    if (NT_SUCCESS(st)) st = PcRegisterPhysicalConnection(d, w, 1, t, 0);
    if (w) w->Release();
    if (t) t->Release();
    if (NT_SUCCESS(st) && gRec && Reg(L"Mic", 1)) {             // the speakers stay even if this fails
        PUNKNOWN mw = NULL, mt = NULL;
        Wave *rm = new (POOL_FLAG_NON_PAGED) Wave;
        Topo *rt = new (POOL_FLAG_NON_PAGED) Topo;
        NTSTATUS ms = rm && rt ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
        if (NT_SUCCESS(ms)) { rm->mic = rt->mic = TRUE; ms = Sub(d, irp, CLSID_PortTopology, rt, r, L"MicTopology", &mt); }
        if (NT_SUCCESS(ms)) ms = Sub(d, irp, CLSID_PortWaveRT, rm, r, L"MicWave", &mw);
        if (NT_SUCCESS(ms)) ms = PcRegisterPhysicalConnection(d, mt, 1, mw, 1);
        if (!NT_SUCCESS(ms)) Log("microphone: %x", ms);
        if (mw) mw->Release();
        if (mt) mt->Release();
        if (rm) rm->Release();
        if (rt) rt->Release();
    }
    if (wm) wm->Release();
    if (tm) tm->Release();
    KeSetEvent(&gKick, 0, FALSE);
    LogFlush();
    return st;
}
extern "C" DRIVER_ADD_DEVICE AddDevice;
NTSTATUS AddDevice(PDRIVER_OBJECT drv, PDEVICE_OBJECT pdo) { return PcAddAdapterDevice(drv, pdo, StartDevice, 8, 0); }
static PDRIVER_UNLOAD gPcUnload;
static VOID Unload(PDRIVER_OBJECT d)
{
    InterlockedExchange(&gEnd, 1); KeSetEvent(&gKick, 0, FALSE);
    if (gThread) { KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL); ObDereferenceObject(gThread); }
    GprDown(); HwClose();
    if (gRing) MmFreeContiguousMemorySpecifyCache(gRing, (PIECE * Q_PIECES + 0xFFF) & ~0xFFFu, MmNonCached);
    if (gRec) MmFreeContiguousMemorySpecifyCache(gRec, R_SLOT * R_PIECES, MmNonCached);
    Log("unloaded"); LogFlush();
    if (gPcUnload) gPcUnload(d);
}
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING r)
{
    PHYSICAL_ADDRESS lo, hi, bd;
    HANDLE h;
    NTSTATUS st;
    lo.QuadPart = 0; hi.QuadPart = 0xFFFFFFFF; bd.QuadPart = 0;
    HwInit();
    KeInitializeSpinLock(&gS.lock); KeInitializeSpinLock(&gR.lock); KeInitializeEvent(&gKick, SynchronizationEvent, FALSE);
    Log("nxaudio " VER);
    gRing = (LONG *)MmAllocateContiguousMemorySpecifyCache((PIECE * Q_PIECES + 0xFFF) & ~0xFFFu, lo, hi, bd, MmNonCached);
    if (!gRing) return STATUS_INSUFFICIENT_RESOURCES;
    gRingPa = (ULONGLONG)MmGetPhysicalAddress(gRing).QuadPart;
    gRec = (UCHAR *)MmAllocateContiguousMemorySpecifyCache(R_SLOT * R_PIECES, lo, hi, bd, MmNonCached);
    if (gRec) { RtlZeroMemory(gRec, R_SLOT * R_PIECES); gRecPa = (ULONGLONG)MmGetPhysicalAddress(gRec).QuadPart; }
    st = PcInitializeAdapterDriver(d, r, AddDevice);
    if (NT_SUCCESS(st)) st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
    if (!NT_SUCCESS(st)) { if (gRec) MmFreeContiguousMemorySpecifyCache(gRec, R_SLOT * R_PIECES, MmNonCached); MmFreeContiguousMemorySpecifyCache(gRing, (PIECE * Q_PIECES + 0xFFF) & ~0xFFFu, MmNonCached); return st; }
    ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, NULL, KernelMode, &gThread, NULL); ZwClose(h);
    gPcUnload = d->DriverUnload; d->DriverUnload = Unload;
    return STATUS_SUCCESS;
}
extern "C" void *volatile NxRelocAnchor = (void *)DriverEntry;
