// NX789J CPU frequency governor for Windows via CPUCP's SCMI performance protocol (shmem 0x17B4E000, doorbell
// 0x17830104; see tools/cpufreq for the UEFI version). Windows has no perf states on this platform (no _CPC / PEP),
// so this driver does DVFS itself: every PeriodMs it reads per-CPU busy time, takes the busiest CPU of each cluster
// and picks the lowest SCMI level whose frequency covers busy * current * Headroom (schedutil-like).
//   domain 0 = cpu0-5 (384 .. 3532.8 MHz, 16 levels), domain 1 = cpu6-7 (1017.6 .. 4473.6 MHz, 16 levels).
// Service key values (in, re-read every second, all optional):
//   Mode      0 = fixed (Level0 / Level1), 1 = auto (default), 2 = performance (always MaxLevel)
//   MinLevel0/1, MaxLevel0/1 (defaults 0 / 15), Level0/1 (mode 0), Headroom (percent, default 125),
//   DownHoldMs (default 200: a lower level must be wanted this long before stepping down),
//   Thermal: by default the driver does not throttle; Qualcomm's CPUCP/LMh firmware limits clocks itself (e.g.
//   both prime cores busy -> 4.09 GHz; 4.47 GHz only with one busy). Eco = 1 adds an eco cap: every 250 ms both
//   clusters drop one level while the TSENS hotspot is above ThermalC10 (900 = 90 C) and rise one while it is below
//   ThermalC10 - ThermalBandC10 (50), never below ThermalFloor (5).
//   Memory (DDR and last-level cache): nobody else asks for speed under Windows, so it stayed at the boot loader's minimum (copy
//   2.6 GB/s, 350 ns; at full speed 20 GB/s, 110 ns). This driver votes for it by CPU load, in the apps RSC's request slot 0, the
//   way Android does; the power firmware takes the highest of all votes (the GPU has its own). MemMode 1 = by load (default),
//   0 = leave it alone, 2 = always MemLevel (default 9 of 0..11). Out: MemCur (level), MemSets, MemErrs.
//   Calm (default 1): with the screen off one look every CalmMs (default 200) instead of every PeriodMs, and medium memory speed only for
//   load that lasts (average over about 1/4 s). Out: Screen, CalmNow. Numbers go to the registry every 10 s, every second with Watch = 1.
// Out: Cur0/Cur1 (level), MHz0/MHz1, Util0/Util1 (percent), SocC10, Throttle, PeakThrottle, Sets, SetErrors,
//   Ticks, LastStatus.
#include <ntddk.h>

NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG Class, PVOID Buf, ULONG Len, PULONG Ret);

typedef struct {
    LARGE_INTEGER IdleTime, KernelTime, UserTime, DpcTime, InterruptTime;
    ULONG InterruptCount;
} PROC_PERF;

#define NCPU 8
static const ULONG kKHz[2][16] = {
    { 384000, 556800, 748800, 960000, 1152000, 1363200, 1555200, 1785600,
      1996800, 2227200, 2400000, 2745600, 2918400, 3072000, 3321600, 3532800 },
    { 1017600, 1209600, 1401600, 1689600, 1958400, 2246400, 2438400, 2649600,
      2841600, 3072000, 3283200, 3513600, 3840000, 4089600, 4281600, 4473600 },
};
static const ULONG kFirst[2] = { 0, 6 }, kCount[2] = { 6, 2 };

static volatile UCHAR *gShm, *gDb;
static volatile UCHAR *gTm[4];
static const ULONG kTmBase[4] = { 0x0C228000, 0x0C229000, 0x0C22A000, 0x0C22B000 };
static const ULONG kTmCount[4] = { 15, 7, 16, 9 };
static KEVENT gStop;
// GUID_CONSOLE_DISPLAY_STATE: 0 off, 1 on, 2 dimmed
static const GUID kDisplay = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
static volatile LONG gScreen = 1; static PVOID gDispReg; static KEVENT gNudge;
static NTSTATUS DispCb(LPCGUID g, PVOID v, ULONG n, PVOID c)
{
    UNREFERENCED_PARAMETER(g); UNREFERENCED_PARAMETER(c);
    if (v && n == sizeof(ULONG)) { InterlockedExchange(&gScreen, *(ULONG *)v != 0); KeSetEvent(&gNudge, 0, FALSE); }
    return STATUS_SUCCESS;
}
static PVOID gThread;
static UNICODE_STRING gKey;
static WCHAR gKeyBuf[256];

#define R32(off)    (*(volatile ULONG *)(gShm + (off)))

static LONG Scmi(ULONG msg, const ULONG *in, ULONG n, ULONG *out1)
{
    static ULONG token = 0x300;
    ULONG i, t, hdr = msg | (0x13 << 10) | ((token++ & 0x3FF) << 18);
    for (t = 0; t < 100000 && !(R32(4) & 1); t++) KeStallExecutionProcessor(1);
    if (!(R32(4) & 1)) return -1000;
    R32(4) = 0;
    R32(0x10) = 0;
    R32(0x14) = 4 + 4 * n;
    R32(0x18) = hdr;
    for (i = 0; i < n; i++) R32(0x1C + 4 * i) = in[i];
    KeMemoryBarrier();
    *(volatile ULONG *)(gDb + 0x104) = 0;
    for (t = 0; t < 500000 && !(R32(4) & 1); t++) KeStallExecutionProcessor(1);
    if (!(R32(4) & 1) || R32(0x18) != hdr) return -1001;
    if (out1) *out1 = R32(0x20);
    return (LONG)R32(0x1C);
}

// ---- memory speed -------------------------------------------------------------------------------------------------------------
// SH0 (last-level cache) and MC0 (memory): commit, valid, average and peak in the units of this phone's cmd-db; same table as the GPU's
static const ULONG kMem[12] = { 0x60040010, 0x60A2C28B, 0x61BD06F4, 0x644D1134, 0x64F153C5, 0x656DD5B7, 0x66A65A99, 0x68B2A2CA, 0x6A21A886, 0x6BB7AEDE, 0x6D6DB5B6, 0x6F22BC8A };
static volatile UCHAR *gRsc;                            // 0x16520000: requests of the system side
#define TCS(o) (*(volatile ULONG *)(gRsc + 0xD00 + (o)))
static BOOLEAN Vote(ULONG addr, ULONG data)
{
    ULONG t;
    if (TCS(0x24) || TCS(0x2C)) return FALSE;           // somebody is in the middle of a request
    TCS(0x2C) = 0; TCS(0x08) = 1;
    TCS(0x34) = 8 | (1 << 8) | (1 << 16); TCS(0x38) = addr; TCS(0x3C) = data; TCS(0x2C) = 1;
    TCS(0x24) = 0; TCS(0x24) = 1 << 16; TCS(0x24) = (1 << 16) | (1 << 24);
    KeMemoryBarrier();
    for (t = 0; t < 1000 && !(TCS(0x40) & (1 << 16)); t++) KeStallExecutionProcessor(2);
    TCS(0x24) = 1 << 16; TCS(0x24) = 0; TCS(0x2C) = 0; TCS(0x08) = 1;
    return t < 1000;
}
static BOOLEAN MemSet(ULONG l) { return Vote(0x50000, kMem[l]) && Vote(0x50004, kMem[l]); }

static void RegSet(HANDLE h, PCWSTR n, ULONG v)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, n);
    ZwSetValueKey(h, &s, 0, REG_DWORD, &v, sizeof(v));
}

static ULONG RegGetD(HANDLE h, PCWSTR n, ULONG def)
{
    UNICODE_STRING s;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len;
    RtlInitUnicodeString(&s, n);
    if (!NT_SUCCESS(ZwQueryValueKey(h, &s, KeyValuePartialInformation, k, sizeof(buf), &len)) || k->Type != REG_DWORD)
        return def;
    return *(ULONG *)k->Data;
}

static HANDLE OpenKey(PUNICODE_STRING name, ACCESS_MASK acc)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    InitializeObjectAttributes(&oa, name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NT_SUCCESS(ZwOpenKey(&h, acc, &oa)) ? h : NULL;
}

// SoC max temperature (SocC10 below) in 0.1 C straight from TSENS (same sensors as nxtemp), or -1000 if none valid
#include "../syscache.h"
#include "../nxgpu/bb.h"
#include "../ufswatch.h"
// The processor's share of the system cache (Android's table: slice 1, 5 MB, on from the start). SysCache = 1 on, 0 off (read again every second);
// out: SysCacheState (0 on, 1..7 what failed, 100 off, 101 = the phone died in here the last time: SysCacheTry must be deleted first).
static void SysCache(HANDLE h, ULONG want)
{
    static const LLCC_SLICE t = { 1, 1, 0, 1, 0, 5120, 0xFFFFFFFF };
    static ULONG now = 2, dead, set;
    ULONG e;
    want = want != 0;
    if (want == now || dead) return;
    if (now == 2 && !want) { now = 0; RegSet(h, L"SysCacheState", 100); return; }
    if (!set) {
        if (RegGetD(h, L"SysCacheTry", 0)) { dead = 1; RegSet(h, L"SysCacheState", 101); return; }
        RegSet(h, L"SysCacheTry", 1);
        if (!NT_SUCCESS(ZwFlushKey(h))) return;
        e = LlccCheck(); if (!e) e = LlccSetup(&t);
        if (e) { dead = 1; RegSet(h, L"SysCacheState", e); return; }
    }
    e = LlccSwitch(t.sid, want != 0);
    if (!set) { set = 1; RegSet(h, L"SysCacheTry", 0); }
    now = want;
    RegSet(h, L"SysCacheState", e ? e : want ? 0 : 100);
}

static LONG SocC10(void)
{
    LONG max = -1000;
    ULONG z, i;
    for (z = 0; z < 4; z++) {
        if (!gTm[z]) continue;
        for (i = 0; i < kTmCount[z]; i++) {
            ULONG v = *(volatile ULONG *)(gTm[z] + 0xA0 + 4 * i);
            LONG c = (LONG)(v & 0xFFF);
            if (!(v & (1u << 21))) continue;
            if (c & 0x800) c -= 0x1000;
            if (c > max) max = c;
        }
    }
    return max;
}

typedef struct {
    ULONG mode, eco, minL[2], maxL[2], fixL[2], headroom, downHoldMs, target, band, floorL, period, memMode, memLevel, calm, calmMs, watch;
} CFG;

static void LoadCfg(HANDLE h, CFG *c)
{
    c->mode = RegGetD(h, L"Mode", 1);
    c->minL[0] = RegGetD(h, L"MinLevel0", 0);
    c->minL[1] = RegGetD(h, L"MinLevel1", 0);
    c->maxL[0] = RegGetD(h, L"MaxLevel0", 15);
    c->maxL[1] = RegGetD(h, L"MaxLevel1", 15);
    c->fixL[0] = RegGetD(h, L"Level0", 11);
    c->fixL[1] = RegGetD(h, L"Level1", 9);
    c->headroom = RegGetD(h, L"Headroom", 125);
    c->downHoldMs = RegGetD(h, L"DownHoldMs", 64);
    c->eco = RegGetD(h, L"Eco", 0);
    c->target = RegGetD(h, L"ThermalC10", 900);
    c->band = RegGetD(h, L"ThermalBandC10", 50);
    c->floorL = RegGetD(h, L"ThermalFloor", 5);
    c->period = RegGetD(h, L"PeriodMs", 15);
    c->memMode = RegGetD(h, L"MemMode", 1);
    c->calm = RegGetD(h, L"Calm", 1); c->calmMs = RegGetD(h, L"CalmMs", 200); c->watch = RegGetD(h, L"Watch", 0);
    if (c->calmMs < 15 || c->calmMs > 1000) c->calmMs = 200;
    c->memLevel = RegGetD(h, L"MemLevel", 9); if (c->memLevel > 11) c->memLevel = 11;
    for (ULONG d = 0; d < 2; d++) {
        if (c->maxL[d] > 15) c->maxL[d] = 15;
        if (c->minL[d] > c->maxL[d]) c->minL[d] = c->maxL[d];
        if (c->fixL[d] > 15) c->fixL[d] = 15;
    }
    if (c->period < 10) c->period = 10;
    if (c->period > 1000) c->period = 1000;
    if (c->headroom < 100) c->headroom = 100;
}

static ULONG Busy(const PROC_PERF *a, const PROC_PERF *b)
{
    LONGLONG tot = (a->KernelTime.QuadPart - b->KernelTime.QuadPart) + (a->UserTime.QuadPart - b->UserTime.QuadPart);   // kernel includes idle
    LONGLONG busy = tot - (a->IdleTime.QuadPart - b->IdleTime.QuadPart);
    return tot <= 0 || busy <= 0 ? 0 : busy >= tot ? 100 : (ULONG)(busy * 100 / tot);
}

static void Worker(PVOID ctx)
{
    // Load is judged over the last WIN samples (78 ms; 15 = one clock tick, 16 would wait for two): one sample is a single clock tick for Windows' accounting, so a
    // thread that works for a moment looked like 100 % and kept both clusters near the top (8 % busy at 4.2 GHz in FurMark).
    #define WIN 5
    static PROC_PERF hist[WIN + 1][NCPU], cur[NCPU];
    ULONG hn = 0, full[2] = { 0, 0 };
    CFG c;
    ULONG lvl[2] = { 16, 16 }, want, d, i, ret, ticks = 0, sets = 0, errs = 0, util[2] = { 0, 0 };
    ULONG downMs[2] = { 0, 0 };
    LONG last = 0, soc = -1000;
    ULONG thr = 0, peakThr = 0;
    BOOLEAN havePrev = FALSE;
    ULONG mem = 99, memWant, memDown = 0, memSets = 0, memErrs = 0, memAvg = 0, sinceCfg = 0, sinceReg = 0;
    BOOLEAN slow = FALSE;
    HANDLE h;
    UNREFERENCED_PARAMETER(ctx);
    KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);   // keep governing under full user load

    h = OpenKey(&gKey, KEY_ALL_ACCESS);
    if (!h) PsTerminateSystemThread(STATUS_UNSUCCESSFUL);
    LoadCfg(h, &c);
    SysCache(h, RegGetD(h, L"SysCache", 0));

    for (;;) {
        LARGE_INTEGER wait;
        ULONG cap[2];

        if (NT_SUCCESS(ZwQuerySystemInformation(8 /* SystemProcessorPerformanceInformation */, cur, sizeof(cur), &ret))) {
            if (havePrev) {
                PROC_PERF *prev = hist[(hn - 1) % (WIN + 1)], *old = hist[(hn > WIN ? hn - WIN : 0) % (WIN + 1)];
                for (d = 0; d < 2; d++) {
                    ULONG best = 0, now = 0;
                    for (i = kFirst[d]; i < kFirst[d] + kCount[d] && i < ret / sizeof(PROC_PERF); i++) {
                        ULONG u = Busy(&cur[i], &old[i]), v = Busy(&cur[i], &prev[i]);
                        if (u > best) best = u;
                        if (v > now) now = v;
                    }
                    util[d] = best;
                    full[d] = now >= 95 ? full[d] + 1 : 0;
                }
            }
            RtlCopyMemory(hist[hn++ % (WIN + 1)], cur, sizeof(cur));
            havePrev = TRUE;
        }

        // thermal: every 250 ms step the cap down one level while above target, up one while below target - band
        if (ticks % (250 / c.period ? 250 / c.period : 1) == 0) {
            soc = SocC10();
            if (!c.eco) thr = 0;   // default: leave throttling to Qualcomm's firmware (CPUCP / LMh)
            else if (soc < 0) thr = 15;
            else if (soc > (LONG)c.target) { if (thr < 15) thr++; }
            else if (soc < (LONG)(c.target - c.band)) { if (thr > 0) thr--; }
            if (thr > peakThr) peakThr = thr;
        }
        for (d = 0; d < 2; d++) {
            ULONG fl = c.floorL < c.maxL[d] ? c.floorL : c.maxL[d];
            cap[d] = c.maxL[d] > thr ? c.maxL[d] - thr : 0;
            if (cap[d] < fl) cap[d] = fl;
        }

        for (d = 0; d < 2; d++) {
            ULONG curL = lvl[d] < 16 ? lvl[d] : 8;
            if (c.mode == 0) want = c.fixL[d];
            else if (c.mode == 2) want = cap[d];
            else {
                // needed kHz = util * current kHz * headroom
                ULONGLONG need = (ULONGLONG)kKHz[d][curL] * util[d] * c.headroom / 10000;
                for (want = 0; want < 15 && kKHz[d][want] < need; want++) ;
                if (full[d] == 1 && want < 5) want = 5;     // a full clock tick of work: medium
                if (full[d] >= 2 && want < 11) want = 11;   // busy for 32 ms without a pause: most of the way at once
                if (util[d] >= 90) want = 15;               // nearly all of it: the top (capped below)
            }
            if (want < c.minL[d]) want = c.minL[d];
            if (want > cap[d]) want = cap[d];
            if (lvl[d] < 16 && want < lvl[d] && c.mode == 1) {
                // step down only after DownHoldMs, and one level-group at a time
                downMs[d] += c.period;
                if (downMs[d] < c.downHoldMs) continue;
                if (lvl[d] - want > 4) want = lvl[d] - 4;
            }
            downMs[d] = 0;
            if (want != lvl[d]) {
                ULONG set[2] = { d, want };
                last = Scmi(0x7, set, 2, NULL);
                if (last == 0) { lvl[d] = want; sets++; }
                else errs++;
            }
        }

        // memory: up at once, down after half a second of less
        if (gRsc && c.memMode) {
            ULONG u = 0;                                // work: MHz of the busier cluster's busiest core
            for (d = 0; d < 2; d++) { ULONG w = lvl[d] < 16 ? kKHz[d][lvl[d]] / 1000 * util[d] / 100 : 0; if (w > u) u = w; }
            memAvg = slow ? u : (memAvg * 15 + u) / 16;
            memWant = c.memMode == 2 ? c.memLevel : u >= 1200 ? 9 : (c.calm ? memAvg : u) >= 500 ? 7 : (c.calm ? memAvg : u) >= 200 ? 5 : 1;
            if (memWant >= mem || mem == 99) memDown = 0;
            else if ((memDown += c.period) < (c.calm ? 250u : 500u)) memWant = mem;
            if (memWant != mem) { memDown = 0; if (MemSet(memWant)) { mem = memWant; memSets++; } else memErrs++; }
        }

        UfsWatch(c.period, soc, (lvl[0] & 255) | (lvl[1] & 255) << 8);
        ++ticks;
        if ((sinceCfg += c.period) >= 1000) {
            sinceReg += sinceCfg; sinceCfg = 0;
            LoadCfg(h, &c);
            slow = c.calm && !gScreen;
            if (slow) c.period = c.calmMs;
        }
        if (sinceReg >= (c.watch || !c.calm ? 1000u : 10000u)) {
            sinceReg = 0;
            RegSet(h, L"Screen", (ULONG)gScreen); RegSet(h, L"CalmNow", slow);
            RegSet(h, L"UfsStalls", gUfsStalls); RegSet(h, L"UfsLongMs", gUfsLong); RegSet(h, L"UfsKind", gUfsKind);
            SysCache(h, RegGetD(h, L"SysCache", 0));
            for (d = 0; d < 2; d++) {
                ULONG l = lvl[d] < 16 ? lvl[d] : 0;
                RegSet(h, d ? L"Cur1" : L"Cur0", lvl[d]);
                RegSet(h, d ? L"MHz1" : L"MHz0", kKHz[d][l] / 1000);
                RegSet(h, d ? L"Util1" : L"Util0", util[d]);
            }
            RegSet(h, L"Throttle", thr);
            RegSet(h, L"PeakThrottle", peakThr);
            RegSet(h, L"SocC10", (ULONG)soc);
            RegSet(h, L"Sets", sets);
            RegSet(h, L"SetErrors", errs);
            RegSet(h, L"LastStatus", (ULONG)last);
            RegSet(h, L"Ticks", ticks);
            RegSet(h, L"MemCur", mem); RegSet(h, L"MemSets", memSets); RegSet(h, L"MemErrs", memErrs);
        }
        wait.QuadPart = -10000LL * c.period;
        {
            PVOID o[2] = { &gStop, &gNudge };
            NTSTATUS w = KeWaitForMultipleObjects(2, o, WaitAny, Executive, KernelMode, FALSE, &wait, NULL);
            if (w == STATUS_WAIT_0) break;
            if (w == STATUS_WAIT_1) { LoadCfg(h, &c); slow = c.calm && !gScreen; if (slow) c.period = c.calmMs; }   // the screen went on or off
        }
    }
    ZwClose(h);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void Unload(PDRIVER_OBJECT d)
{
    UNREFERENCED_PARAMETER(d);
    if (gDispReg) { PoUnregisterPowerSettingCallback(gDispReg); gDispReg = NULL; }
    KeSetEvent(&gStop, 0, FALSE);
    if (gThread) {
        KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(gThread);
    }
    if (gShm && gDb) {   // leave sane boot-like clocks behind
        ULONG s0[2] = { 0, 11 }, s1[2] = { 1, 9 };
        Scmi(0x7, s0, 2, NULL);
        Scmi(0x7, s1, 2, NULL);
    }
    if (gRsc) { MemSet(9); MmUnmapIoSpace((PVOID)gRsc, 0x1000); }       // fast until the next one takes over
    if (gShm) MmUnmapIoSpace((PVOID)gShm, 0x1000);
    if (gDb) MmUnmapIoSpace((PVOID)gDb, 0x1000);
    for (ULONG z = 0; z < 4; z++) if (gTm[z]) MmUnmapIoSpace((PVOID)gTm[z], 0x1000);
    if (gUfs) MmUnmapIoSpace((PVOID)gUfs, 0x1000);
    BbClose(0x1000);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    PHYSICAL_ADDRESS pa;
    HANDLE t;
    NTSTATUS st;

    d->DriverUnload = Unload;
    gKey.Buffer = gKeyBuf;
    gKey.MaximumLength = sizeof(gKeyBuf);
    RtlCopyUnicodeString(&gKey, reg);
    pa.QuadPart = 0x17B4E000;
    gShm = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = 0x17830000;
    gDb = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!gShm || !gDb) {
        if (gShm) MmUnmapIoSpace((PVOID)gShm, 0x1000);
        if (gDb) MmUnmapIoSpace((PVOID)gDb, 0x1000);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (ULONG z = 0; z < 4; z++) { pa.QuadPart = kTmBase[z]; gTm[z] = MmMapIoSpaceEx(pa, 0x1000, PAGE_READONLY | PAGE_NOCACHE); }
    BbOpen(0xE000, 0x1000, 0x3442584E);
    pa.QuadPart = 0x1D84000; gUfs = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = 0x16520000; gRsc = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    KeInitializeEvent(&gStop, NotificationEvent, FALSE); KeInitializeEvent(&gNudge, SynchronizationEvent, FALSE);
    (void)PoRegisterPowerSettingCallback(NULL, &kDisplay, DispCb, NULL, &gDispReg);
    st = PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
    if (NT_SUCCESS(st)) {
        ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &gThread, NULL);
        ZwClose(t);
    }
    return st;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
