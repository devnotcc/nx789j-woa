// The screen side of nxdisp (mode 2). The boot firmware left the panel on: CTL0 drives INTF1 (DSI0, command mode refreshing
// itself), VIG0 and VIG1 each fetch half of the columns of a 1216x2688 picture at 0xFC800000. The hypervisor lets the
// display read only that region (43 MB = three pictures), so pictures are shown from there: three slots, flipped by the
// source address of the two pipes, taken by the hardware at the next refresh. The display's MMU is not touched.
#define PAN_W      1216u
#define PAN_H      2688u
#define PAN_PITCH  4864u
#define SPLASH     0xFC800000u
#define SLOT_BYTES 0xD00000u                                    // 13 MB, whole megabytes
#define SLOTS      3
#define MDSS_PA    0x0AE00000u
#define MDSS_LEN   0x47000u
#define R_CTL0     0x16000u
#define R_FLUSH    (R_CTL0 + 0x18)
#define R_VIG(n)   (0x5000u + 0x2000u * (n))
#define R_INTF1    0x36000u
#define R_FRAMES   (R_INTF1 + 0xAC)
#define R_AUTOREF  (R_INTF1 + 0x2B4)
#define R_TEAR     (R_INTF1 + 0x288)
#define FLUSH_ALL  0x20003u                                     // CTL, VIG0, VIG1

static volatile UCHAR *gMd;
static PUCHAR gSlot[SLOTS];
static LONG gShownSlot, gNextSlot;                              // on the panel; written and waiting for the refresh (-1 none)
static ALLOC *gShown;                                           // the picture Windows shows now (one reference)
static LONGLONG gShownPa, gNextPa;                              // by the address Windows gave
static volatile LONG gPending, gVsyncOn, gScrUp, gDirty, gVisible = 1, gTimerOn;
static ULONG gHz = 60, gRate = 60, gMaxHz = 60, gFit, gZero, gFrame, gFlips, gVsyncs, gCopyUs, gCopyMax, gCopies, gLate;
static LONGLONG gLastVsync;
static PEX_TIMER gTimer;
static KEVENT gScrEvt, gTaken, gScrStop;
static PVOID gScrThread;
static KDPC gScrDpc;
static FAST_MUTEX gBackLock;
static struct { ALLOC *a; LONGLONG pa; } gWish[64];             // flips asked for at any interrupt level
static volatile LONG gWishIn, gWishOut;
static DXGK_DISPLAY_INFORMATION gPost;

static LONGLONG gTakenAt;
static LONGLONG gSlotAt[SLOTS];                                 // when a picture of a program was last shown from here
static ULONG gMoves, gMoveUs;
static volatile ULONG gTakes;                                   // pictures the display took

static LONGLONG Now(void) { ULONG64 q; return (LONGLONG)KeQueryInterruptTimePrecise(&q); }
// The last 128 accesses to the display's registers go into the black box (+0xC100), each before it happens
static volatile ULONG *BbMd(ULONG o, ULONG v)
{
    static volatile LONG n;
    volatile ULONG *e;
    ULONG i;
    if (!gBb) return NULL;
    i = (ULONG)InterlockedIncrement(&n);
    e = gBb + 0x8100 / 4 + 4 * (i & 127);
    e[1] = v; e[2] = BbUs(); e[3] = KeGetCurrentProcessorNumberEx(NULL) | i << 8; e[0] = o;
    __dsb(_ARM64_BARRIER_SY);
    return e;
}
static ULONG Md(ULONG o) { volatile ULONG *e = BbMd(o, 0xFFFFFFFF); ULONG v = READ_REGISTER_ULONG((volatile ULONG *)(gMd + o)); if (e) e[1] = v; return v; }
static void MdSet(ULONG o, ULONG v) { BbMd(o | 1, v); WRITE_REGISTER_ULONG((volatile ULONG *)(gMd + o), v); }

static volatile LONG gHold;                                     // no new pictures: the panel is being changed over
// ---- refresh ------------------------------------------------------------------------------------------------------------------
static ULONG gPlanes, gPlaneTell;                               // flips came as planes; Parameters\\PlaneTell: then answer as planes too
static BOOLEAN TellVsync(PVOID x)
{
    DXGKARGCB_NOTIFY_INTERRUPT_DATA d;
    UNREFERENCED_PARAMETER(x);
    RtlZeroMemory(&d, sizeof(d));
    d.InterruptType = DXGK_INTERRUPT_CRTC_VSYNC;
    d.CrtcVsync.VidPnTargetId = 0;
    d.CrtcVsync.PhysicalAddress.QuadPart = gShownPa;
    if (gPlanes && gPlaneTell) {
        static DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO v;
        v.LayerIndex = 0; v.Enabled = TRUE; v.PhysicalAddress.QuadPart = gShownPa;
        RtlZeroMemory(&d, sizeof(d));
        d.InterruptType = DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY;
        d.CrtcVsyncWithMultiPlaneOverlay.MultiPlaneOverlayVsyncInfoCount = 1;
        d.CrtcVsyncWithMultiPlaneOverlay.pMultiPlaneOverlayVsyncInfo = &v;
    }
    gDx.DxgkCbNotifyInterrupt(gDx.DeviceHandle, &d);
    gDx.DxgkCbQueueDpc(gDx.DeviceHandle);
    return TRUE;
}
static void TimerIn(LONG us) { if (gTimer) ExSetTimer(gTimer, -10LL * us, 0, NULL); }
static void TimerWake(void) { if (gScrUp && !InterlockedExchange(&gTimerOn, 1)) TimerIn(100); }
// ---- pictures started by hand -------------------------------------------------------------------------------------------------
// The panel keeps its picture by itself. Its own repeating refresh fetches the next picture 2.3 ms after the last one, so whatever
// a game finishes later than that came a whole refresh later. Here each picture is started when it is ready (and the last one is
// out, 6 ms); the hardware takes it at once and sends it at the panel's next beat. The old picture is free from that moment on.
#define SEND 61000LL                                            // from the beat until a picture is out, 0.1 us
static KSPIN_LOCK gKickLock;
static BOOLEAN gKick, gFlying, gOwe, gLatch;                    // by hand; a picture is being sent; Windows waits to hear of a flip; not taken yet
static ULONG gFlyF, gKicks, gKickBad;
static LONGLONG gOutAt;                                         // when the picture being sent should be out
static LONG gOutMin = 99999, gOutMax = -99999, gSpins;
static LONGLONG gFlyAt, gBeat, gBeatAt, gPer = 83080;           // start of the last one; a beat; the next one to tell Windows
static void KickTaken(void)
{
    gTakes++; gShownSlot = gNextSlot; gNextSlot = -1; gShownPa = gNextPa;
    gPending = 0; gOwe = 1; gLatch = 0; PrimStep(TRUE);
    KeSetEvent(&gTaken, 2, FALSE);
}
static void KickStep(void)
{
    KIRQL q;
    BOOLEAN tell = FALSE;
    LONGLONG now, e, n, at;
    KeAcquireSpinLock(&gKickLock, &q);
    BbSet(2, BbUs()); BbSet(3, 1);
    now = Now();
    if (!gKick || !gScrUp) { gTimerOn = 0; KeReleaseSpinLock(&gKickLock, q); return; }
    // At 144 Hz only 0.8 ms are left between "out" and the next beat, less than Windows' timers can be trusted with: with a picture
    // waiting the last bit is watched
    if (gFlying && gPending && gHz == 144 && gOutAt && now > gOutAt - 4000 && now < gOutAt + 2500) {
        gSpins++;
        while (Md(R_FRAMES) == gFlyF && (now = Now()) < gOutAt + 2500) KeStallExecutionProcessor(8);
    }
    if (gFlying && Md(R_FRAMES) != gFlyF) {                     // it is out: that also says when the beat was
        gFlying = 0; gKickBad = 0;
        if (gLatch && !(Md(R_FLUSH) & FLUSH_ALL)) KickTaken();
        if (gOutAt) { LONG d = (LONG)((now - gOutAt) / 10); gOutMin = min(gOutMin, d); gOutMax = max(gOutMax, d); }
        at = now - SEND;
        if (!gBeat) { gBeat = at; gBeatAt = now + 10000; }
        n = (at - gBeat + gPer / 2) / gPer; e = at - gBeat - n * gPer;
        // seen late now and then (this timer, or a start just after the beat), but never early
        if (n > 0 && n < 300 && e > -20000 && e < 20000) gBeat += n * gPer + (e < 0 ? e / 2 : e / 32);
        else if (n > 0) gBeat = at;
        e = (gBeatAt - gBeat) % gPer; if (e < 0) e += gPer; if (e > gPer / 2) e -= gPer;
        gBeatAt -= e;                                           // the beats Windows hears of stay on the panel's
    } else if (gFlying && now - gFlyAt > 1000000) {
        gFlying = 0;
        if (++gKickBad >= 3) {                                  // not for this display: its own refresh again
            gKick = 0; MdSet(R_AUTOREF, 0x80000000 | gHz / gRate); gTimerOn = 0;
            Log("pictures by hand do not get out: the panel's own refresh is back");
            KeReleaseSpinLock(&gKickLock, q);
            TimerWake();
            return;
        }
    }
    if (gPanSlept) {                                            // nothing to show it to: the next picture after the wake-up takes it along
        if (gPending && !gFlying && !gHold) KickTaken();
    } else if (!gFlying && !gHold && (gPending || (gVsyncOn && now - gFlyAt > 10000000))) {      // (once a second anyway, for the beat)
        BbSet(3, 2); BbSet(4, BbUs());
        gFlyF = Md(R_FRAMES); gFlyAt = now; gFlying = 1; gKicks++;
        gLatch = gPending != 0;
        MdSet(R_FLUSH, FLUSH_ALL); __dsb(_ARM64_BARRIER_SY);
        MdSet(R_CTL0 + 0x1C, 1); __dsb(_ARM64_BARRIER_SY);
        for (ULONG i = 0; i < 20 && (Md(R_FLUSH) & FLUSH_ALL); i++) KeStallExecutionProcessor(5);
        if (gLatch && !(Md(R_FLUSH) & FLUSH_ALL)) KickTaken();
    }
    n = gPer * (gHz / gRate);
    if (now >= gBeatAt) {
        gBeatAt += ((now - gBeatAt) / n + 1) * n;
        gLastVsync = now;
        if (gVsyncOn || gOwe) { tell = TRUE; gOwe = 0; gVsyncs++; }
    }
    at = 0;
    if (gFlying) { at = gBeat + SEND; if (at < gFlyAt + SEND) at += ((gFlyAt + SEND - at) / gPer + 1) * gPer; gOutAt = at; at = max(at - (gHz == 144 ? 3000 : 500), now + 1500); }
    if ((gVsyncOn || gOwe) && (!at || gBeatAt < at)) at = gBeatAt;
    if (at) { gTimerOn = 1; ExSetTimer(gTimer, -max(at - now, 500), 0, NULL); }
    else { gTimerOn = 0; KeMemoryBarrier(); if (gVsyncOn || gPending) { gTimerOn = 1; ExSetTimer(gTimer, -1000, 0, NULL); } }
    KeReleaseSpinLock(&gKickLock, q);
    if (tell) { BOOLEAN r; gDx.DxgkCbSynchronizeExecution(gDx.DeviceHandle, TellVsync, NULL, 0, &r); }
}
static BOOLEAN KickPeriod(ULONG hz)                             // PASSIVE_LEVEL, nobody else starts pictures: 26 of them one right after the other
{
    LONGLONG at[27], t = 0, m = 0;
    ULONG beats = 0;
    for (ULONG i = 0; i <= 26; i++) {
        ULONG f = Md(R_FRAMES);
        MdSet(R_FLUSH, FLUSH_ALL); __dsb(_ARM64_BARRIER_SY);
        MdSet(R_CTL0 + 0x1C, 1); __dsb(_ARM64_BARRIER_SY);
        for (t = Now(); Md(R_FRAMES) == f; KeStallExecutionProcessor(5)) if (Now() - t > 500000) return FALSE;
        at[i] = t = Now();
    }
    // a picture that missed its beat counts for two (that made 7.22 ms out of 6.93 once)
    for (ULONG i = 3; i <= 26; i++) { LONGLONG d = at[i] - at[i - 1]; if (!m || d < m) m = d; }
    m = max(m, 9600000 / hz);
    for (ULONG i = 3; i <= 26; i++) beats += (ULONG)max((at[i] - at[i - 1] + m / 2) / m, 1);
    t = (at[26] - at[2]) / beats;
    if (t < 9600000 / hz || t > 10400000 / hz) { Log("a beat of %u us instead of %u", (ULONG)(t / 10), 1000000 / hz); return FALSE; }
    gPer = t;
    return TRUE;
}
static void KickEnd(void)                                       // any interrupt level; the panel refreshes itself again
{
    if (!gKick) return;
    gKick = 0;
    for (ULONG i = 0; i < 300 && gFlying && Md(R_FRAMES) == gFlyF; i++) KeStallExecutionProcessor(50);
    gFlying = 0;
    MdSet(R_AUTOREF, 0x80000001);
}
// Watches the panel's frame counter: sleeps until shortly before the next refresh, then looks every 0.3 ms
static void TimerFired(PEX_TIMER t, PVOID x)
{
    ULONG f, next, period = 1000000 / gRate;
    LONGLONG now = Now();
    BOOLEAN r, taken = FALSE;
    UNREFERENCED_PARAMETER(t); UNREFERENCED_PARAMETER(x);
    if (!gScrUp) { gTimerOn = 0; return; }
    if (gKick) { KickStep(); return; }
    if (gPending && !(Md(R_FLUSH) & FLUSH_ALL)) {
        gTakes++; gShownSlot = gNextSlot; gNextSlot = -1; gShownPa = gNextPa;
        gPending = 0; taken = TRUE; PrimStep(TRUE);
        KeSetEvent(&gTaken, 2, FALSE);
    }
    f = Md(R_FRAMES);
    // The new picture is taken a moment before the panel counts the refresh: that is one beat, not two
    if (f != gFrame && !taken && gTakenAt && now - gTakenAt < (LONGLONG)period * 5) { gFrame = f; gTakenAt = 0; TimerIn(period - 900); return; }
    if (taken) gTakenAt = f == gFrame ? now : 0;
    if (f != gFrame || taken || now - gLastVsync > 400000) {    // (40 ms without a frame: say so anyway, Windows waits for it)
        if (f == gFrame && !taken) gLate++;
        r = taken && gTakenAt;                                  // the count for this beat is still to come
        next = r ? 300 : period - 900;
        gFrame = f; gLastVsync = now; gVsyncs++;
        if (gVsyncOn || taken) gDx.DxgkCbSynchronizeExecution(gDx.DeviceHandle, TellVsync, NULL, 0, &r);
        if (!gVsyncOn && !gPending) {
            gTimerOn = 0;
            if ((gVsyncOn || gPending) && !InterlockedExchange(&gTimerOn, 1)) TimerIn(300);
            return;
        }
        TimerIn(next);
        return;
    }
    TimerIn(300);
}

#include "panel.inc"

// ---- showing a picture -----------------------------------------------------------------------------------------------------------
static void PipesTo(LONG slot)
{
    __dsb(_ARM64_BARRIER_SY);                                   // the copy is out before the display reads it
    for (ULONG n = 0; n < 2; n++) MdSet(R_VIG(n) + 0x14, SPLASH + (ULONG)slot * SLOT_BYTES);
    __dsb(_ARM64_BARRIER_SY);
    MdSet(R_FLUSH, FLUSH_ALL);
}
static LONG SlotOf(ALLOC *a)                                    // -1: ordinary memory
{
    return a && a->mem && a->mem->slot && !a->t.offset && a->t.pitch == PAN_PITCH && a->t.width == PAN_W && a->t.height == PAN_H ? (LONG)a->mem->slot - 1 : -1;
}
// A program (a full-screen game, or the desktop after it) shows pictures from ordinary memory: they move into the display's
// memory for good, instead of being copied there every time. Out goes whoever showed nothing from there for the longest time.
static LONG Settle(ALLOC *a)
{
    LONG best = -1;
    LONGLONG t0 = Now();
    static LONGLONG since, off;
    static ULONG n;
    BOOLEAN ok;
    if (gGpu.version < 3 || !a || !a->mem || a->t.offset || a->t.pitch != PAN_PITCH || a->t.width != PAN_W || a->t.height != PAN_H || !(a->t.flags & NX_TAG_PRIMARY)) return -1;
    for (LONG s = 0; s < SLOTS; s++) if (s != gShownSlot && s != gNextSlot && (best < 0 || gSlotAt[s] < gSlotAt[best])) best = s;
    if (best < 0 || t0 - gSlotAt[best] < 1000000) return -1;    // in use in the last 0.1 s: more pictures than places
    if (t0 - since > 10000000) { since = t0; n = 0; }
    if (++n > 6) off = t0 + 50000000;                           // no going round in circles: copy for the next 5 s
    if (t0 < off) return -1;
    ExAcquireFastMutex(&gMoveLock);
    ok = gGpu.Take(a->mem, (ULONG)best);
    ExReleaseFastMutex(&gMoveLock);
    gMoves++; gMoveUs = (ULONG)((Now() - t0) / 10);
    if (gMoves < 40) Log("picture %p moves to slot %d: %s, %u us", a, best, ok ? "ok" : "FAILED", gMoveUs);
    if (!ok) gSlotAt[best] = t0;                                // not again at once
    return ok ? best : -1;
}
static void ShowNow(ALLOC *a, LONGLONG pa)
{
    LARGE_INTEGER t;
    LONG s;
    LONGLONG t0, us;
    PUCHAR p;
    t.QuadPart = -600000;
    if (gPending) { KeWaitForSingleObject(&gTaken, Executive, KernelMode, FALSE, &t); if (gPending) { Log("the panel does not take a picture: flush %08x", Md(R_FLUSH)); gPending = 0; } }
    s = SlotOf(a);
    if (s < 0 && gVisible) s = Settle(a);
    if (s >= 0 && gVisible) { gZero++; gSlotAt[s] = Now(); goto show; }         // drawn in place: nothing to copy
    if (!gVisible && a && a->mem) { gShownPa = pa; return; }
    s = -1;                                                     // the longest unused one
    for (LONG i = 0; i < SLOTS; i++) if (i != gShownSlot && i != gNextSlot && (s < 0 || gSlotAt[i] < gSlotAt[s])) s = i;
    if (gGpu.version >= 3 && a) {                               // its owner, if any, keeps its picture elsewhere
        ExAcquireFastMutex(&gMoveLock);
        gGpu.Take(NULL, (ULONG)s);
        ExReleaseFastMutex(&gMoveLock);
    }
    t0 = Now();
    ExAcquireFastMutex(&gBackLock);
    p = gVisible ? Pixels(a) : NULL;
    if (p) {
        ULONG w = min(a->t.width, PAN_W) * 4, h = min(a->t.height, PAN_H);
        if (a->t.width != PAN_W || a->t.height != PAN_H) {      // a smaller screen mode without Direct3D: nearest pixel, whole panel
            for (ULONG y = 0; y < PAN_H; y++) {
                const ULONG *in = (const ULONG *)(p + (SIZE_T)(y * a->t.height / PAN_H) * a->t.pitch);
                ULONG *o = (ULONG *)(gSlot[s] + (SIZE_T)y * PAN_PITCH);
                for (ULONG x = 0; x < PAN_W; x++) o[x] = in[x * a->t.width / PAN_W];
            }
        } else if (a->t.pitch == PAN_PITCH && w == PAN_PITCH) RtlCopyMemory(gSlot[s], p, (SIZE_T)h * PAN_PITCH);
        else for (ULONG y = 0; y < h; y++) RtlCopyMemory(gSlot[s] + (SIZE_T)y * PAN_PITCH, p + (SIZE_T)y * a->t.pitch, w);
    } else RtlZeroMemory(gSlot[s], (SIZE_T)PAN_H * PAN_PITCH);
    ExReleaseFastMutex(&gBackLock);
    us = (Now() - t0) / 10;
    gCopies++; gCopyUs += (ULONG)us; if (us > gCopyMax) gCopyMax = (ULONG)us;
show:
    KeClearEvent(&gTaken);
    if (gKick) {
        KIRQL q;
        __dsb(_ARM64_BARRIER_SY);                               // the picture is out before the display reads it
        KeAcquireSpinLock(&gKickLock, &q);
        for (ULONG n = 0; n < 2; n++) MdSet(R_VIG(n) + 0x14, SPLASH + (ULONG)s * SLOT_BYTES);
        gNextSlot = s; gNextPa = pa; PrimStep(FALSE);
        gPending = 1;
        KeReleaseSpinLock(&gKickLock, q);
        KickStep();
        return;
    }
    gNextSlot = s; gNextPa = pa; PrimStep(FALSE);
    PipesTo(s);
    KeMemoryBarrier();
    gPending = 1;
    TimerWake();
}
static void Snap(void)
{
    UNICODE_STRING n = RTL_CONSTANT_STRING(L"\\SystemRoot\\Temp\\nxslot.raw");
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE f;
    PUCHAR b;
    LONG s = gShownSlot;
    ULONG tries = 0;
    LONGLONG t0;
    ULONG fl;
    if (s < 0 || !(b = ExAllocatePool2(POOL_FLAG_PAGED | POOL_FLAG_UNINITIALIZED, (SIZE_T)PAN_PITCH * PAN_H, TAG))) return;
    RtlZeroMemory(b, (SIZE_T)PAN_PITCH * PAN_H);
    {                                                           // one whole picture: the panel keeps it as long as the copy takes (0.1 s)
        LARGE_INTEGER d;
        d.QuadPart = -10000;
        gHold = 1;
        for (ULONG i = 0; i < 20 && gFlying; i++) KeDelayExecutionThread(KernelMode, FALSE, &d);
        fl = gTakes; KeMemoryBarrier(); s = gShownSlot; t0 = Now();
        if (s >= 0) RtlCopyMemory(b, gSlot[s], (SIZE_T)PAN_PITCH * PAN_H);
        if (fl != gTakes || s != gShownSlot) tries = 200;
        gHold = 0;
    }
    t0 = (Now() - t0) / 10;
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateFile(&f, GENERIC_WRITE | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) {
        for (ULONG y = 0; y < PAN_H; y += 64) {
            ZwWriteFile(f, NULL, NULL, NULL, &io, b + (SIZE_T)y * PAN_PITCH, PAN_PITCH * 64, NULL, NULL);
        }
        ZwClose(f);
        Log("snapshot of slot %d: %s, copied in %u us, %u tries", s, tries < 200 ? "one whole picture" : "MIXED", (ULONG)t0, tries);
    }
    ExFreePoolWithTag(b, TAG);
}
// Does anybody draw into the picture that is on the panel? 2048 spots of it are read again and again: they must not change
// before the next flip. Control: the same for a place that is not shown, which must change while a program draws.
static ULONG64 Spots(LONG s)
{
    ULONG64 h = 14695981039346656037ull;
    for (ULONG i = 0; i < 2048; i++) h = (h ^ *(volatile ULONG *)(gSlot[s] + (SIZE_T)(i * 21 / 16) * PAN_PITCH + (i * 389 % PAN_W) * 4)) * 1099511628211ull;
    return h;
}
static void TearTest(void)
{
    LONGLONG t0 = Now(), t, first = 0, tm = 0;
    ULONG64 was = 0, h, other[SLOTS] = { 0 };
    ULONG f = 0, reads = 0, pics = 0, bad = 0, badpics = 0, ctl = 0, lastbad = 0;
    LONG s, last = -1;
    while (Now() - t0 < 20000000) {
        s = gShownSlot; f = gVsyncs; t = Now();
        if (s < 0 || s >= SLOTS) break;
        h = Spots(s); tm += Now() - t;
        KeMemoryBarrier();
        if (s != gShownSlot) { last = -1; continue; }           // changed over meanwhile: says nothing
        reads++;
        if (s != last) { last = s; was = h; pics++; first = Now(); }
        else if (h != was) { was = h; bad++; if (lastbad != pics) { lastbad = pics; badpics++; if (badpics <= 5) Log("tear test: slot %d changed %u us after it came on, refresh %u", s, (ULONG)((Now() - first) / 10), f); } }
        if (!(reads & 7)) { LONG o = (s + 1 + (reads >> 3) % (SLOTS - 1)) % SLOTS; h = Spots(o); if (other[o] && other[o] != h) ctl++; other[o] = h; }
    }
    Log("tear test: %u reads (%u us each) of %u pictures, %u changed while shown (%u times); control: other places changed %u times", reads, reads ? (ULONG)(tm / 10 / reads) : 0, pics, badpics, bad, ctl);
}
// Every picture the panel gets for 15 s (test, registry Seq): time, slot, the most common colour's share and 8 x 8 brightness values, into nxseq.raw.
// Finds what single photos miss: one bad picture among many, an old one shown again, jumps in brightness.
typedef struct { ULONG us; UCHAR slot, share, luma, mixed; UCHAR cell[64]; } SEQ;
static void SeqTake(LONG s, SEQ *o)
{
    ULONG sum[64] = { 0 }, all = 0, most = 0;
    USHORT bin[512] = { 0 };
    for (ULONG cy = 0; cy < 8; cy++) for (ULONG cx = 0; cx < 8; cx++) for (ULONG k = 0; k < 16; k++) {
        ULONG v = *(volatile ULONG *)(gSlot[s] + (SIZE_T)(cy * 336 + 10 + k * 20) * PAN_PITCH + (cx * 152 + 7 + (k * 61) % 140) * 4);
        ULONG b = v & 0xFF, g = (v >> 8) & 0xFF, d = (v >> 16) & 0xFF, l = (d * 2 + g * 5 + b) >> 3, h = (d >> 5) << 6 | (g >> 5) << 3 | b >> 5;
        sum[cy * 8 + cx] += l; all += l;
        if (++bin[h] > most) most = bin[h];
    }
    for (ULONG i = 0; i < 64; i++) o->cell[i] = (UCHAR)(sum[i] >> 4);
    o->luma = (UCHAR)(all >> 10); o->share = (UCHAR)(most * 100 >> 10); o->slot = (UCHAR)s;
}
static void Seq(void)
{
    UNICODE_STRING nm = RTL_CONSTANT_STRING(L"\\SystemRoot\\Temp\\nxseq.raw");
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE f;
    ULONG n = 0, max = 2600, took = gTakes, missed = 0;
    LONGLONG t0 = Now();
    SEQ *q = ExAllocatePool2(POOL_FLAG_NON_PAGED, max * sizeof(*q), TAG), again;
    if (!q) return;
    while (Now() - t0 < 150000000 && n < max) {
        ULONG k = gTakes;
        LONG s;
        if (k == took) { KeStallExecutionProcessor(50); continue; }
        missed += k - took - 1; took = k;
        KeMemoryBarrier(); s = gShownSlot;
        if (s < 0 || s >= SLOTS) continue;
        q[n].us = (ULONG)((Now() - t0) / 10);
        SeqTake(s, &q[n]);
        KeStallExecutionProcessor(2500);                        // the same picture a little later: still being drawn?
        SeqTake(s, &again);
        q[n].mixed = gTakes == took && RtlCompareMemory(q[n].cell, again.cell, 64) != 64;
        n++;
    }
    InitializeObjectAttributes(&oa, &nm, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateFile(&f, GENERIC_WRITE | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) {
        ZwWriteFile(f, NULL, NULL, NULL, &io, q, n * sizeof(*q), NULL, NULL);
        ZwClose(f);
    }
    Log("sequence: %u pictures recorded, %u missed", n, missed);
    ExFreePoolWithTag(q, TAG);
}
static void ScrMain(PVOID x)
{
    PVOID ev[2] = { &gScrEvt, &gScrStop };
    UNREFERENCED_PARAMETER(x);
    KeSetPriorityThread(KeGetCurrentThread(), 17);
    while (KeWaitForMultipleObjects(2, ev, WaitAny, Executive, KernelMode, FALSE, NULL, NULL) == STATUS_WAIT_0) {
        ALLOC *a = NULL;
        LONGLONG pa = gShownPa;
        while (gWishOut != gWishIn) {                           // only the newest counts
            if (a) { PrimGot(a, FALSE); AllocPut(a); }
            a = gWish[gWishOut & 63].a; pa = gWish[gWishOut & 63].pa;
            gWishOut++;
        }
        if (a) {
            if (gShown) AllocPut(gShown);
            gShown = a; gFlips++; PrimGot(a, TRUE);
        } else if (!InterlockedExchange(&gDirty, 0)) continue;
        else if (gPending) pa = gNextPa;
        InterlockedExchange(&gDirty, 0);
        ShowNow(gShown, pa);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static void ScrDpcMain(PKDPC d, PVOID c, PVOID a, PVOID b) { UNREFERENCED_PARAMETER(d); UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(a); UNREFERENCED_PARAMETER(b); KeSetEvent(&gScrEvt, 2, FALSE); }
static void ScrDraw(ALLOC *a)                                   // something was painted into a picture: is it on the screen?
{
    if (gScrUp && a && a == gShown) { gDirty = 1; KeSetEvent(&gScrEvt, 2, FALSE); }
}
static void ScrStats(void)                                      // helper thread, every 250 ms
{
    static ULONG n, f0, v0, c0, u0, z0, k0, quiet;
    if (gScrUp && RegGet(L"Snap", 0)) { RegSet(L"Snap", 0); Snap(); }
    if (gScrUp && RegGet(L"Tear", 0)) { RegSet(L"Tear", 0); TearTest(); }
    if (gScrUp && RegGet(L"Seq", 0)) { RegSet(L"Seq", 0); Seq(); }
    if (!gScrUp || ++n % 40) return;
    if (gFlips - f0 || quiet++ < 3) {
        ULONG bn = gBlts, bu = BltUs();
        Log("10 s: flips %u direct %u copies %u (%u us, most %u) refreshes %u sent %u (beat %u us) late %u moves %u waits %u (unfinished %u) holds %u of %u, given up %u window copies %u (%u us) out %d..%d spins %d", gFlips - f0, gZero - z0, gCopies - c0, gCopies - c0 ? (gCopyUs - u0) / (gCopies - c0) : 0,
            gCopyMax, gVsyncs - v0, gKicks - k0, (ULONG)gPer / 10, gLate, gMoves, gWaits, gUnfinished, gOffBusy, gOffAsks, gOffLate, bn, bu, gOutMin, gOutMax, gSpins);
        gOutMin = 99999; gOutMax = -99999; gSpins = 0;
    }
    k0 = gKicks; f0 = gFlips; v0 = gVsyncs; c0 = gCopies; u0 = gCopyUs; z0 = gZero; gCopyMax = 0;
}

// ---- start and stop -----------------------------------------------------------------------------------------------------------------
static ULONG Reg32(ULONG pa)
{
    PHYSICAL_ADDRESS a;
    volatile UCHAR *p;
    ULONG v = 0;
    a.QuadPart = pa & ~0xFFFu;
    if ((p = MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE)) == NULL) return 0;
    v = READ_REGISTER_ULONG((volatile ULONG *)(p + (pa & 0xFFF)));
    MmUnmapIoSpace((PVOID)p, 0x1000);
    return v;
}
NTSTATUS ScrStart(void)
{
    PHYSICAL_ADDRESS a;
    EXT_SET_PARAMETERS nope;
    NTSTATUS st = gDx.DxgkCbAcquirePostDisplayOwnership(gDx.DeviceHandle, &gPost);
    ULONG ahb;
    UNREFERENCED_PARAMETER(nope);
    Log("boot screen: %08x %ux%u pitch %u format %u at %llx", st, gPost.Width, gPost.Height, gPost.Pitch, gPost.ColorFormat, gPost.PhysicAddress.QuadPart);
    if (!NT_SUCCESS(st) || !gPost.Width) {
        gPost.Width = PAN_W; gPost.Height = PAN_H; gPost.Pitch = PAN_PITCH; gPost.ColorFormat = D3DDDIFMT_X8R8G8B8;
        gPost.PhysicAddress.QuadPart = SPLASH; gPost.TargetId = 0; gPost.AcpiId = 0;
    }
    if (gPost.Width != PAN_W || gPost.Height != PAN_H || gPost.PhysicAddress.QuadPart != SPLASH) return STATUS_NOT_SUPPORTED;
    // a register read with its clock off would hang the phone: ask the clock controllers first
    ahb = Reg32(0x127004);
    if (!(ahb & 1)) { Log("display bus clock is off: %08x", ahb); return STATUS_NOT_SUPPORTED; }
    if (!(Reg32(0x0AF09000) >> 31) || (Reg32(0x0AF080B0) & 0x80000001) != 1 || (Reg32(0x0AF08010) & 0x80000001) != 1) { Log("display is not powered"); return STATUS_NOT_SUPPORTED; }
    a.QuadPart = MDSS_PA;
    if (!gMd && (gMd = MmMapIoSpaceEx(a, MDSS_LEN, PAGE_READWRITE | PAGE_NOCACHE)) == NULL) return STATUS_NO_MEMORY;
    if (Md(R_CTL0 + 0xF4) != 2 || (Md(R_CTL0 + 0xFC) & 0x30000) != 0x30000 || Md(R_VIG(0)) != (PAN_H << 16 | PAN_W / 2) || (Md(R_VIG(0) + 0x24) & 0xFFFF) != PAN_PITCH) {
        Log("display set up differently: intf %x pipes %x size %x stride %x", Md(R_CTL0 + 0xF4), Md(R_CTL0 + 0xFC), Md(R_VIG(0)), Md(R_VIG(0) + 0x24));
        return STATUS_NOT_SUPPORTED;
    }
    for (ULONG i = 0; i < SLOTS; i++) {
        a.QuadPart = SPLASH + i * SLOT_BYTES;
        if (!gSlot[i] && (gSlot[i] = MmMapIoSpaceEx(a, SLOT_BYTES, PAGE_READWRITE | PAGE_WRITECOMBINE)) == NULL) return STATUS_NO_MEMORY;
    }
    gShownSlot = (LONG)((Md(R_VIG(0) + 0x14) - SPLASH) / SLOT_BYTES);
    if (gShownSlot < 0 || gShownSlot >= SLOTS) gShownSlot = 0;
    gNextSlot = -1; gPending = 0; gVisible = 1; gShownPa = 0; gDirty = 0; gVsyncOn = 0; gTimerOn = 0;
    gWishIn = gWishOut = 0;
    Log("panel: refresh %08x tear %08x height %08x frames %u slot %d", Md(R_AUTOREF), Md(R_TEAR), Md(R_INTF1 + 0x28C), Md(R_FRAMES), gShownSlot);
    if (Md(R_AUTOREF) == 0x80000002) MdSet(R_AUTOREF, 0x80000001);      // the firmware refreshes at every second beat only
    gHz = 60; gHold = 0;
    if (RegGet(L"Hz", 60) >= 120) PanelTo120();
    gRate = gMaxHz = gHz;
    ExInitializeFastMutex(&gBackLock);
    KeInitializeEvent(&gScrEvt, SynchronizationEvent, FALSE);
    KeInitializeEvent(&gTaken, SynchronizationEvent, FALSE);
    KeInitializeEvent(&gScrStop, NotificationEvent, FALSE);
    KeInitializeDpc(&gScrDpc, ScrDpcMain, NULL);
    if (!gTimer && (gTimer = ExAllocateTimer(TimerFired, NULL, EX_TIMER_HIGH_RESOLUTION)) == NULL) return STATUS_NO_MEMORY;
    gKick = 0; gFlying = gOwe = gLatch = 0; gBeat = 0; gKickBad = 0;
    if (gDs && RegGet(L"Kick", 1)) {
        MdSet(R_AUTOREF, 1);
        if (DsWait(0x08, 6, 0, 60)) { gKick = 1; if (!KickPeriod(gHz)) { gKick = 0; MdSet(R_AUTOREF, 0x80000001); } } else { MdSet(R_AUTOREF, 0x80000001); Log("display never idle: %08x", Ds(0x08)); }
    }
    Log("pictures are started %s, a beat is %u us", gKick ? "by hand" : "by the panel's refresh", (ULONG)(gPer / 10));
    if (gKick && gHz >= 120 && RegGet(L"Hz", 60) >= 144) gMaxHz = 144;       // Windows chooses between the two, see CommitRate
    gScrUp = 1;
    if (!(gScrThread = Spawn(ScrMain, NULL))) { gScrUp = 0; return STATUS_NO_MEMORY; }
    return STATUS_SUCCESS;
}
void ScrStop(void)
{
    LARGE_INTEGER t;
    if (!gScrUp) return;
    Join(&gScrThread, &gScrStop);
    t.QuadPart = -500000;
    if (gPending) KeWaitForSingleObject(&gTaken, Executive, KernelMode, FALSE, &t);
    KickEnd();
    if (gShownSlot != 0) {                                      // whoever comes next draws at the start of the region
        RtlCopyMemory(gSlot[0], gSlot[gShownSlot], (SIZE_T)PAN_H * PAN_PITCH);
        PipesTo(0);
    }
    gScrUp = 0;
    KeFlushQueuedDpcs();
    if (gTimer) { ExDeleteTimer(gTimer, TRUE, TRUE, NULL); gTimer = NULL; }
    while (gWishOut != gWishIn) AllocPut(gWish[gWishOut++ & 63].a);
    if (gShown) { AllocPut(gShown); gShown = NULL; }
}

// ---- the monitor -----------------------------------------------------------------------------------------------------------------------
static NTSTATUS ChildRelations(const PVOID c, PDXGK_CHILD_DESCRIPTOR r, ULONG n)
{
    UNREFERENCED_PARAMETER(c);
    if (!gScrUp) return STATUS_SUCCESS;
    Log("child relations: %u bytes", n);
    if (n < 2 * sizeof(*r)) return STATUS_BUFFER_TOO_SMALL;
    RtlZeroMemory(r, sizeof(*r));
    r->ChildDeviceType = TypeVideoOutput;
    r->ChildCapabilities.HpdAwareness = (DXGK_CHILD_DEVICE_HPD_AWARENESS)RegGet(L"Hpd", HpdAwarenessAlwaysConnected);
    r->ChildCapabilities.Type.VideoOutput.InterfaceTechnology = (D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY)RegGet(L"Vot", (ULONG)D3DKMDT_VOT_INTERNAL);
    r->ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    return STATUS_SUCCESS;
}
static NTSTATUS ChildStatus(const PVOID c, PDXGK_CHILD_STATUS s, BOOLEAN nd)
{
    UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(nd);
    Log("child status: type %u uid %u", s->Type, s->ChildUid);
    if (s->Type == StatusConnection) s->HotPlug.Connected = TRUE;
    else if (s->Type == StatusRotation) s->Rotation.Angle = 0;
    else return STATUS_NOT_SUPPORTED;
    return STATUS_SUCCESS;
}
#define H_BLANK 160u
#define V_BLANK 32u
static void Timing(UCHAR *d, ULONG hz)                          // an EDID detailed timing
{
    ULONG clk = (PAN_W + H_BLANK) * (PAN_H + V_BLANK) / 100 * hz / 100, mmw = 72, mmh = 158;
    d[0] = (UCHAR)clk; d[1] = (UCHAR)(clk >> 8);
    d[2] = (UCHAR)PAN_W; d[3] = (UCHAR)H_BLANK; d[4] = (UCHAR)((PAN_W >> 8) << 4);
    d[5] = (UCHAR)PAN_H; d[6] = (UCHAR)V_BLANK; d[7] = (UCHAR)((PAN_H >> 8) << 4);
    d[8] = 80; d[9] = 20; d[10] = 16 << 4 & 0xF0 | 4; d[11] = 16 >> 4 << 2;
    d[12] = (UCHAR)mmw; d[13] = (UCHAR)mmh; d[14] = 0; d[17] = 0x1E;
}
static NTSTATUS ChildDescriptor(const PVOID c, ULONG uid, PDXGK_DEVICE_DESCRIPTOR d)
{
    static const UCHAR head[] = { 0, 255, 255, 255, 255, 255, 255, 0, 0x3B, 0x0A /* NXJ */, 0x89, 0x07, 0, 0, 0, 0, 1, 36, 1, 4, 0xA5, 7, 16, 0x78, 0x06,
                                  0xEE, 0x91, 0xA3, 0x54, 0x4C, 0x99, 0x26, 0x0F, 0x50, 0x54 };
    UCHAR e[128], sum = 0;
    ULONG n;
    UNREFERENCED_PARAMETER(c);
    if (uid || d->DescriptorOffset >= 128) return STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
    RtlZeroMemory(e, sizeof(e));
    RtlCopyMemory(e, head, sizeof(head));
    for (n = 38; n < 54; n++) e[n] = 1;
    Timing(e + 54, gMaxHz);
    Timing(e + 72, 60);
    e[93] = 0xFC; RtlCopyMemory(e + 95, "RedMagic 10S\n", 13);
    if (gMaxHz == 144) Timing(e + 108, 120); else e[111] = 0x10;
    for (n = 0; n < 127; n++) sum += e[n];
    e[127] = (UCHAR)(0 - sum);
    n = min(128 - d->DescriptorOffset, d->DescriptorLength);
    RtlCopyMemory(d->DescriptorBuffer, e + d->DescriptorOffset, n);
    return STATUS_SUCCESS;
}

// ---- modes ----------------------------------------------------------------------------------------------------------------------------------
static void Signal(D3DKMDT_VIDEO_SIGNAL_INFO *s, ULONG hz)
{
    s->VideoStandard = D3DKMDT_VSS_OTHER;
    s->ActiveSize.cx = PAN_W; s->ActiveSize.cy = PAN_H;
    s->TotalSize.cx = PAN_W + H_BLANK; s->TotalSize.cy = PAN_H + V_BLANK;
    s->VSyncFreq.Numerator = hz; s->VSyncFreq.Denominator = 1;
    s->HSyncFreq.Numerator = (PAN_H + V_BLANK) * hz; s->HSyncFreq.Denominator = 1;
    s->PixelRate = (SIZE_T)(PAN_W + H_BLANK) * (PAN_H + V_BLANK) * hz;
    s->ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
}
#define ADDED(st) ((st) == STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET ? STATUS_SUCCESS : (st))
// Smaller modes: the Direct3D part draws them onto a picture of the panel's size (nx_turn). Upright here; turned, Windows swaps the sides.
static const USHORT kSize[][2] = { { PAN_W, PAN_H }, { 1080, 2388 }, { 912, 2016 }, { 810, 1792 }, { 608, 1344 },     // the panel's shape
    { 1080, 1920 }, { 900, 1600 }, { 768, 1366 }, { 720, 1280 }, { 1050, 1680 }, { 900, 1440 }, { 800, 1280 },
    { 1080, 1440 }, { 1024, 1280 }, { 960, 1280 }, { 768, 1024 }, { 600, 800 }, { 480, 640 } };
static NTSTATUS AddSource(const DXGK_VIDPNSOURCEMODESET_INTERFACE *f, D3DKMDT_HVIDPNSOURCEMODESET set, D3DDDIFORMAT fmt, ULONG w, ULONG h)
{
    D3DKMDT_VIDPN_SOURCE_MODE *m;
    NTSTATUS st = f->pfnCreateNewModeInfo(set, &m);
    if (!NT_SUCCESS(st)) return st;
    m->Type = D3DKMDT_RMT_GRAPHICS;
    m->Format.Graphics.PrimSurfSize.cx = m->Format.Graphics.VisibleRegionSize.cx = w;
    m->Format.Graphics.PrimSurfSize.cy = m->Format.Graphics.VisibleRegionSize.cy = h;
    m->Format.Graphics.Stride = (w * 4 + 255) & ~255u;
    m->Format.Graphics.PixelFormat = fmt;
    m->Format.Graphics.ColorBasis = D3DKMDT_CB_SCRGB;
    m->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;
    st = f->pfnAddMode(set, m);
    if (!NT_SUCCESS(st)) f->pfnReleaseModeInfo(set, m);
    return ADDED(st);
}
static NTSTATUS AddTarget(const DXGK_VIDPNTARGETMODESET_INTERFACE *f, D3DKMDT_HVIDPNTARGETMODESET set, ULONG hz)
{
    D3DKMDT_VIDPN_TARGET_MODE *m;
    NTSTATUS st = f->pfnCreateNewModeInfo(set, &m);
    if (!NT_SUCCESS(st)) return st;
    Signal(&m->VideoSignalInfo, hz);
    m->Preference = hz == gMaxHz ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED;
    st = f->pfnAddMode(set, m);
    if (!NT_SUCCESS(st)) f->pfnReleaseModeInfo(set, m);
    return ADDED(st);
}
static NTSTATUS MonitorMode(const DXGKARG_RECOMMENDMONITORMODES *A, ULONG hz)
{
    D3DKMDT_MONITOR_SOURCE_MODE *m;
    NTSTATUS st = A->pMonitorSourceModeSetInterface->pfnCreateNewModeInfo(A->hMonitorSourceModeSet, &m);
    if (!NT_SUCCESS(st)) return st;
    Signal(&m->VideoSignalInfo, hz);
    m->Origin = D3DKMDT_MCO_DRIVER;
    m->Preference = hz == gMaxHz ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED;
    m->ColorBasis = D3DKMDT_CB_SRGB;
    m->ColorCoeffDynamicRanges.FirstChannel = m->ColorCoeffDynamicRanges.SecondChannel = m->ColorCoeffDynamicRanges.ThirdChannel = 8;
    st = A->pMonitorSourceModeSetInterface->pfnAddMode(A->hMonitorSourceModeSet, m);
    if (!NT_SUCCESS(st)) A->pMonitorSourceModeSetInterface->pfnReleaseModeInfo(A->hMonitorSourceModeSet, m);
    return ADDED(st);
}
static NTSTATUS APIENTRY MonitorModes(const HANDLE h, const DXGKARG_RECOMMENDMONITORMODES *A)
{
    NTSTATUS st = MonitorMode(A, gMaxHz);
    UNREFERENCED_PARAMETER(h);
    if (NT_SUCCESS(st) && gMaxHz == 144) st = MonitorMode(A, 120);
    if (NT_SUCCESS(st) && gMaxHz > 60) st = MonitorMode(A, 60);
    return st;
}
static NTSTATUS APIENTRY VidPnOk(const HANDLE h, DXGKARG_ISSUPPORTEDVIDPN *A) { UNREFERENCED_PARAMETER(h); A->IsVidPnSupported = TRUE; return STATUS_SUCCESS; }
static NTSTATUS APIENTRY NoFunctional(const HANDLE h, const DXGKARG_RECOMMENDFUNCTIONALVIDPN *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN; }
static NTSTATUS APIENTRY NoTopology(const HANDLE h, const DXGKARG_RECOMMENDVIDPNTOPOLOGY *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_GRAPHICS_NO_RECOMMENDED_VIDPN_TOPOLOGY; }

// Fills in what is still open on one path: source modes, target modes, scaling, rotation
static NTSTATUS OnePath(const DXGKARG_ENUMVIDPNCOFUNCMODALITY *A, const DXGK_VIDPN_INTERFACE *v, D3DKMDT_HVIDPNTOPOLOGY top, const DXGK_VIDPNTOPOLOGY_INTERFACE *t,
                        const D3DKMDT_VIDPN_PRESENT_PATH *p)
{
    D3DKMDT_HVIDPN n = A->hConstrainingVidPn;
    D3DKMDT_VIDPN_PRESENT_PATH np = *p;
    BOOLEAN mine = A->EnumPivot.VidPnSourceId == p->VidPnSourceId && A->EnumPivot.VidPnTargetId == p->VidPnTargetId, change = FALSE;
    static ULONG n0;
    ULONG sw = 0, sh = 0;
    NTSTATUS st;
    if (n0++ < 60) Log("ask: pivot %u rotation %u (support %x) scaling %u", A->EnumPivotType, p->ContentTransformation.Rotation,
                       *(const UINT *)&p->ContentTransformation.RotationSupport, p->ContentTransformation.Scaling);
    {
        D3DKMDT_HVIDPNSOURCEMODESET set;
        const DXGK_VIDPNSOURCEMODESET_INTERFACE *f;
        const D3DKMDT_VIDPN_SOURCE_MODE *pin = NULL;
        if (!NT_SUCCESS(st = v->pfnAcquireSourceModeSet(n, p->VidPnSourceId, &set, &f))) return st;
        f->pfnAcquirePinnedModeInfo(set, &pin);
        if (pin && n0 < 60) Log("  source pinned %ux%u stride %u fmt %u", pin->Format.Graphics.PrimSurfSize.cx, pin->Format.Graphics.PrimSurfSize.cy, pin->Format.Graphics.Stride, pin->Format.Graphics.PixelFormat);
        if (pin) { sw = pin->Format.Graphics.PrimSurfSize.cx; sh = pin->Format.Graphics.PrimSurfSize.cy; f->pfnReleaseModeInfo(set, pin); }
        v->pfnReleaseSourceModeSet(n, set);
        if (!pin && (A->EnumPivotType != D3DKMDT_EPT_VIDPNSOURCE || A->EnumPivot.VidPnSourceId != p->VidPnSourceId)) {
            if (!NT_SUCCESS(st = v->pfnCreateNewSourceModeSet(n, p->VidPnSourceId, &set, &f))) return st;
            for (ULONG i = 0; i < ARRAYSIZE(kSize) && NT_SUCCESS(st); i++) if (NT_SUCCESS(st = AddSource(f, set, D3DDDIFMT_X8R8G8B8, kSize[i][0], kSize[i][1]))) st = AddSource(f, set, D3DDDIFMT_A8R8G8B8, kSize[i][0], kSize[i][1]);
            // games ask for full-screen modes in their own format, most of all red-green-blue; no modes there and some work on with 0x0
            for (ULONG i = 0; i < ARRAYSIZE(kSize) && NT_SUCCESS(st) && !RegGet(L"OneFormat", 0); i++) if (NT_SUCCESS(st = AddSource(f, set, D3DDDIFMT_A8B8G8R8, kSize[i][0], kSize[i][1]))) st = AddSource(f, set, D3DDDIFMT_A2B10G10R10, kSize[i][0], kSize[i][1]);
            if (!NT_SUCCESS(st) || !NT_SUCCESS(st = v->pfnAssignSourceModeSet(n, p->VidPnSourceId, set))) { v->pfnReleaseSourceModeSet(n, set); return st; }
        }
    }
    if (A->EnumPivotType != D3DKMDT_EPT_VIDPNTARGET || A->EnumPivot.VidPnTargetId != p->VidPnTargetId) {
        D3DKMDT_HVIDPNTARGETMODESET set;
        const DXGK_VIDPNTARGETMODESET_INTERFACE *f;
        const D3DKMDT_VIDPN_TARGET_MODE *pin = NULL;
        if (!NT_SUCCESS(st = v->pfnAcquireTargetModeSet(n, p->VidPnTargetId, &set, &f))) return st;
        f->pfnAcquirePinnedModeInfo(set, &pin);
        if (pin) f->pfnReleaseModeInfo(set, pin);
        v->pfnReleaseTargetModeSet(n, set);
        if (!pin) {
            if (!NT_SUCCESS(st = v->pfnCreateNewTargetModeSet(n, p->VidPnTargetId, &set, &f))) return st;
            st = AddTarget(f, set, 60);
            if (NT_SUCCESS(st) && gMaxHz >= 120) st = AddTarget(f, set, 120);
            if (NT_SUCCESS(st) && gMaxHz == 144) st = AddTarget(f, set, 144);
            if (!NT_SUCCESS(st) || !NT_SUCCESS(st = v->pfnAssignTargetModeSet(n, p->VidPnTargetId, set))) { v->pfnReleaseTargetModeSet(n, set); return st; }
        }
    }
    if (p->ContentTransformation.Scaling == D3DKMDT_VPPS_UNPINNED && !(A->EnumPivotType == D3DKMDT_EPT_SCALING && mine)) {
        RtlZeroMemory(&np.ContentTransformation.ScalingSupport, sizeof(np.ContentTransformation.ScalingSupport));
        if (!sw || (sw == PAN_W && sh == PAN_H)) np.ContentTransformation.ScalingSupport.Identity = 1;
        if (sw != PAN_W || sh != PAN_H) np.ContentTransformation.ScalingSupport.Centered = np.ContentTransformation.ScalingSupport.Stretched
            = np.ContentTransformation.ScalingSupport.AspectRatioCenteredMax = 1;
        change = TRUE;
    }
    if (p->ContentTransformation.Rotation == D3DKMDT_VPPR_UNPINNED && !(A->EnumPivotType == D3DKMDT_EPT_ROTATION && mine)) {
        RtlZeroMemory(&np.ContentTransformation.RotationSupport, sizeof(np.ContentTransformation.RotationSupport));
        np.ContentTransformation.RotationSupport.Identity = np.ContentTransformation.RotationSupport.Offset0 = 1; change = TRUE;
        np.ContentTransformation.RotationSupport.Rotate90 = np.ContentTransformation.RotationSupport.Rotate180 = np.ContentTransformation.RotationSupport.Rotate270 = 1;
    }
    return change ? t->pfnUpdatePathSupportInfo(top, &np) : STATUS_SUCCESS;
}
static NTSTATUS APIENTRY Cofunc(const HANDLE h, const DXGKARG_ENUMVIDPNCOFUNCMODALITY *A)
{
    const DXGK_VIDPN_INTERFACE *v;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *t;
    D3DKMDT_HVIDPNTOPOLOGY top;
    const D3DKMDT_VIDPN_PRESENT_PATH *p, *q;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(h);
    if (!NT_SUCCESS(st = gDx.DxgkCbQueryVidPnInterface(A->hConstrainingVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &v))
        || !NT_SUCCESS(st = v->pfnGetTopology(A->hConstrainingVidPn, &top, &t))) return st;
    st = t->pfnAcquireFirstPathInfo(top, &p);
    if (st == STATUS_GRAPHICS_DATASET_IS_EMPTY) return STATUS_SUCCESS;
    while (NT_SUCCESS(st)) {
        st = OnePath(A, v, top, t, p);
        if (!NT_SUCCESS(st)) { t->pfnReleasePathInfo(top, p); break; }
        st = t->pfnAcquireNextPathInfo(top, p, &q);
        t->pfnReleasePathInfo(top, p);
        if (st == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) return STATUS_SUCCESS;
        p = q;
    }
    Log("modes: %08x", st);
    return st;
}
static void Wish(ALLOC *a, LONGLONG pa)
{
    LONG i = gWishIn;
    if (!a || !gScrUp || i - gWishOut >= 64) return;
    InterlockedIncrement(&a->refs);
    gWish[i & 63].a = a; gWish[i & 63].pa = pa;
    KeMemoryBarrier();
    gWishIn = i + 1;
    KeInsertQueueDpc(&gScrDpc, NULL, NULL);
}
static ULONG gTurn;                                             // D3DKMDT_VIDPN_PRESENT_PATH_ROTATION
static void CommitRate(D3DKMDT_HVIDPN n, const DXGK_VIDPN_INTERFACE *v)     // 60 on the 120 Hz panel: a new picture at every second beat
{
    const DXGK_VIDPNTARGETMODESET_INTERFACE *f;
    D3DKMDT_HVIDPNTARGETMODESET set;
    const D3DKMDT_VIDPN_TARGET_MODE *pin = NULL;
    ULONG hz = gMaxHz;
    if (!NT_SUCCESS(v->pfnAcquireTargetModeSet(n, 0, &set, &f))) return;
    f->pfnAcquirePinnedModeInfo(set, &pin);
    if (pin) {
        if (pin->VideoSignalInfo.VSyncFreq.Denominator) hz = pin->VideoSignalInfo.VSyncFreq.Numerator / pin->VideoSignalInfo.VSyncFreq.Denominator;
        f->pfnReleaseModeInfo(set, pin);
    }
    v->pfnReleaseTargetModeSet(n, set);
    hz = hz < 90 ? 60 : hz < 132 ? 120 : 144;
    if (gMaxHz == 144) { gRate = gHz; PanelRate(hz == 144 ? 144 : 120); }
    gRate = gHz == 120 && hz == 60 ? 60 : gHz;
    if (!gKick) MdSet(R_AUTOREF, 0x80000000 | gHz / gRate);
    Log("refresh rate %u on a %u Hz panel", gRate, gHz);
}
static NTSTATUS APIENTRY Commit(const HANDLE h, const DXGKARG_COMMITVIDPN *A)
{
    const DXGK_VIDPN_INTERFACE *v;
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *f;
    D3DKMDT_HVIDPNSOURCEMODESET set;
    const D3DKMDT_VIDPN_SOURCE_MODE *pin = NULL;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(h);
    if (A->Flags.PathPoweredOff) { Log("commit: path powered off"); return STATUS_SUCCESS; }
    if (!NT_SUCCESS(st = gDx.DxgkCbQueryVidPnInterface(A->hFunctionalVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &v))) return st;
    if (NT_SUCCESS(v->pfnAcquireSourceModeSet(A->hFunctionalVidPn, 0, &set, &f))) {
        f->pfnAcquirePinnedModeInfo(set, &pin);
        Log("commit: %ux%u stride %u format %u primary %p flags %x", pin ? pin->Format.Graphics.PrimSurfSize.cx : 0, pin ? pin->Format.Graphics.PrimSurfSize.cy : 0,
            pin ? pin->Format.Graphics.Stride : 0, pin ? pin->Format.Graphics.PixelFormat : 0, A->hPrimaryAllocation, A->Flags);
        if (pin) f->pfnReleaseModeInfo(set, pin);
        v->pfnReleaseSourceModeSet(A->hFunctionalVidPn, set);
    }
    {
        const DXGK_VIDPNTOPOLOGY_INTERFACE *t;
        D3DKMDT_HVIDPNTOPOLOGY top;
        const D3DKMDT_VIDPN_PRESENT_PATH *p;
        if (NT_SUCCESS(v->pfnGetTopology(A->hFunctionalVidPn, &top, &t)) && t->pfnAcquireFirstPathInfo(top, &p) == STATUS_SUCCESS) {
            gTurn = p->ContentTransformation.Rotation;
            // Windows asks for "keep the shape" by itself whenever nobody chose; most phone games want the whole panel. KeepShape=1: black bars.
            gFit = p->ContentTransformation.Scaling == D3DKMDT_VPPS_CENTERED ? NX_FIT_CENTER
                 : p->ContentTransformation.Scaling == D3DKMDT_VPPS_STRETCHED || !RegGet(L"KeepShape", 0) ? NX_FIT_STRETCH : NX_FIT_ASPECT;
            Log("direction %u scaling %u fit %u", gTurn, p->ContentTransformation.Scaling, gFit);
            t->pfnReleasePathInfo(top, p);
        }
    }
    CommitRate(A->hFunctionalVidPn, v);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY UpdatePath(const HANDLE h, const DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY SetAddress(const HANDLE h, const DXGKARG_SETVIDPNSOURCEADDRESS *A)
{
    static ULONG n;
    UNREFERENCED_PARAMETER(h);
    if (n++ < 30 || (A->Flags.FlipImmediate && n % 64 < 2)) Log("show %p at %llx segment %u flags %x", A->hAllocation, A->PrimaryAddress.QuadPart, A->PrimarySegment, A->Flags.Value);
    Wish(A->hAllocation, A->PrimaryAddress.QuadPart);
    return STATUS_SUCCESS;
}
// From driver model 2.0 on Windows sends the flips of full-screen programs through this call, always, with one plane that is the
// whole screen. Without it Windows calls address 0 (stop code D1, 27 Dec).
static NTSTATUS APIENTRY SetPlanes(const HANDLE h, const DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY *A)
{
    static ULONG n;
    const DXGK_MULTIPLANE_OVERLAY_PLANE *p = A->PlaneCount ? A->pPlanes : NULL;
    UNREFERENCED_PARAMETER(h);
    if (n++ < 30 || n % 4096 == 0)
        Log("planes %u: layer %u on %u %p at %llx segment %u flags %x, from %dx%d to %dx%d", A->PlaneCount, p ? p->LayerIndex : 0, p ? p->Enabled : 0,
            p ? p->hAllocation : NULL, p ? p->AllocationAddress.QuadPart : 0, p ? p->AllocationSegment : 0, A->Flags.Value,
            p ? p->PlaneAttributes.SrcRect.right : 0, p ? p->PlaneAttributes.SrcRect.bottom : 0, p ? p->PlaneAttributes.DstRect.right : 0, p ? p->PlaneAttributes.DstRect.bottom : 0);
    for (UINT i = 0; i < A->PlaneCount; i++)
        if (A->pPlanes[i].LayerIndex == 0 && A->pPlanes[i].Enabled) { gPlanes = 1; Wish(A->pPlanes[i].hAllocation, A->pPlanes[i].AllocationAddress.QuadPart); break; }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY CheckPlanes(const HANDLE h, DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT *A)     // no plane beside the one picture
{
    UNREFERENCED_PARAMETER(h);
    A->Supported = FALSE;
    RtlZeroMemory(&A->ReturnInfo, sizeof(A->ReturnInfo));
    return STATUS_SUCCESS;
}
// The later versions of the same two calls. Windows used version 3 while it shut down (stop code 3B, address 0 again, 27 Dec 16:33).
static NTSTATUS APIENTRY SetPlanes2(const HANDLE h, const DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY2 *A)
{
    UNREFERENCED_PARAMETER(h);
    Log("planes v2: %u flags %x", A->PlaneCount, A->Flags.Value);
    for (UINT i = 0; i < A->PlaneCount; i++)
        if (A->pPlanes[i].LayerIndex == 0 && A->pPlanes[i].Enabled) { gPlanes = 1; Wish(A->pPlanes[i].hAllocation, A->pPlanes[i].AllocationAddress.QuadPart); break; }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY SetPlanes3(const HANDLE h, DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 *A)
{
    static ULONG n;
    UNREFERENCED_PARAMETER(h);
    A->OutputFlags.Value = 0;
    for (UINT i = 0; A->ppPlanes && i < A->PlaneCount; i++) {
        DXGK_MULTIPLANE_OVERLAY_PLANE3 *p = A->ppPlanes[i];
        const DXGK_PRIMARYCONTEXTDATA *c = p && p->ContextCount && p->ppContextData ? p->ppContextData[0] : NULL;
        if (!p) continue;
        p->OutputFlags.Value = 0;
        if (n++ < 30) Log("planes v3: %u of %u, layer %u flags %x %p", i, A->PlaneCount, p->LayerIndex, p->InputFlags.Value, c ? c->hAllocation : NULL);
        if (p->LayerIndex == 0 && p->InputFlags.Enabled && c && c->hAllocation) { gPlanes = 1; Wish(c->hAllocation, c->SegmentAddress.QuadPart); }
    }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY CheckPlanes2(const HANDLE h, DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT2 *A) { UNREFERENCED_PARAMETER(h); A->Supported = FALSE; RtlZeroMemory(&A->ReturnInfo, sizeof(A->ReturnInfo)); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY CheckPlanes3(const HANDLE h, DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *A) { UNREFERENCED_PARAMETER(h); A->Supported = FALSE; RtlZeroMemory(&A->ReturnInfo, sizeof(A->ReturnInfo)); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY PlanesDone(const HANDLE h, const DXGKARG_POSTMULTIPLANEOVERLAYPRESENT *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY Visibility(const HANDLE h, const DXGKARG_SETVIDPNSOURCEVISIBILITY *A)
{
    UNREFERENCED_PARAMETER(h);
    Log("visible: %u", A->Visible);
    gVisible = A->Visible;
    gDirty = 1; KeSetEvent(&gScrEvt, 2, FALSE);
    if (gVisible && gPanDim && !gPanOff) PanelBright(gBright);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY ScanLine(const HANDLE h, DXGKARG_GETSCANLINE *A)
{
    ULONG us = (ULONG)((Now() - gLastVsync) / 10 % (1000000 / gRate)), l = us * (PAN_H + V_BLANK) / (1000000 / gRate);
    UNREFERENCED_PARAMETER(h);
    A->InVerticalBlank = l >= PAN_H;
    A->ScanLine = min(l, PAN_H - 1);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY HwCaps(const HANDLE h, DXGKARG_QUERYVIDPNHWCAPABILITY *A) { UNREFERENCED_PARAMETER(h); RtlZeroMemory(&A->VidPnHWCaps, sizeof(A->VidPnHWCaps)); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY ControlInterrupt(const HANDLE h, const DXGK_INTERRUPT_TYPE t, BOOLEAN on)
{
    UNREFERENCED_PARAMETER(h);
    if (t == DXGK_INTERRUPT_CRTC_VSYNC || t == DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY) { gVsyncOn = on; if (on) TimerWake(); }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY NoPointer(const HANDLE h, const DXGKARG_SETPOINTERPOSITION *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY NoShape(const HANDLE h, const DXGKARG_SETPOINTERSHAPE *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_NOT_SUPPORTED; }
static NTSTATUS APIENTRY NoPalette(const HANDLE h, const DXGKARG_SETPALETTE *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_NOT_SUPPORTED; }

// ---- the blue screen, and handing the screen back ---------------------------------------------------------------------------------------------
static NTSTATUS StopRelease(PVOID c, D3DDDI_VIDEO_PRESENT_TARGET_ID id, PDXGK_DISPLAY_INFORMATION d)
{
    UNREFERENCED_PARAMETER(id);
    StopDevice(c);
    *d = gPost;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY SysEnable(PVOID c, D3DDDI_VIDEO_PRESENT_TARGET_ID id, PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS f, UINT *w, UINT *h, D3DDDIFORMAT *fmt)
{
    UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(id); UNREFERENCED_PARAMETER(f);
    if (!gMd || !gSlot[0]) return STATUS_NOT_SUPPORTED;
    gScrUp = 0;
    KickEnd();
    PipesTo(0);
    *w = PAN_W; *h = PAN_H; *fmt = D3DDDIFMT_A8R8G8B8;
    return STATUS_SUCCESS;
}
static VOID APIENTRY SysWrite(PVOID c, PVOID src, UINT w, UINT h, UINT stride, UINT x, UINT y)
{
    UNREFERENCED_PARAMETER(c);
    for (UINT i = 0; i < h && y + i < PAN_H; i++) {
        const ULONG *s = (const ULONG *)((PUCHAR)src + (SIZE_T)i * stride);
        volatile ULONG *d = (volatile ULONG *)(gSlot[0] + (SIZE_T)(y + i) * PAN_PITCH);
        for (UINT k = 0; k < w && x + k < PAN_W; k++) d[x + k] = s[k];
    }
    __dsb(_ARM64_BARRIER_SY);
}
static void ScreenEntries(DRIVER_INITIALIZATION_DATA *d)
{
    d->DxgkDdiQueryChildRelations = ChildRelations;     d->DxgkDdiQueryChildStatus = ChildStatus;
    d->DxgkDdiQueryDeviceDescriptor = ChildDescriptor;  d->DxgkDdiControlInterrupt = ControlInterrupt;
    if (RegGet(L"Mode", 0) < 2) return;
    d->DxgkDdiIsSupportedVidPn = VidPnOk;               d->DxgkDdiRecommendFunctionalVidPn = NoFunctional;
    d->DxgkDdiEnumVidPnCofuncModality = Cofunc;         d->DxgkDdiSetVidPnSourceAddress = SetAddress;
    d->DxgkDdiSetVidPnSourceVisibility = Visibility;    d->DxgkDdiCommitVidPn = Commit;
    d->DxgkDdiUpdateActiveVidPnPresentPath = UpdatePath; d->DxgkDdiRecommendMonitorModes = MonitorModes;
    d->DxgkDdiRecommendVidPnTopology = NoTopology;      d->DxgkDdiGetScanLine = ScanLine;
    d->DxgkDdiQueryVidPnHWCapability = HwCaps;          d->DxgkDdiSetPointerPosition = NoPointer;
    d->DxgkDdiSetPointerShape = NoShape;                d->DxgkDdiSetPalette = NoPalette;
    d->DxgkDdiStopDeviceAndReleasePostDisplayOwnership = StopRelease;
    gPlaneTell = RegGet(L"PlaneTell", 0);
    d->DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay = SetPlanes; d->DxgkDdiCheckMultiPlaneOverlaySupport = CheckPlanes;
    d->DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay2 = SetPlanes2; d->DxgkDdiCheckMultiPlaneOverlaySupport2 = CheckPlanes2;
    d->DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3 = SetPlanes3; d->DxgkDdiCheckMultiPlaneOverlaySupport3 = CheckPlanes3; d->DxgkDdiPostMultiPlaneOverlayPresent = PlanesDone;
    d->DxgkDdiSystemDisplayEnable = SysEnable;          d->DxgkDdiSystemDisplayWrite = SysWrite;
}
