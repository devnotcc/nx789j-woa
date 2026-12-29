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
//   ThermalC10 - ThermalBandC10 (50), never below ThermalFloor (5). HotC10 (1150 = 115 C) is a last-resort
//   failsafe (cap level 4) that only matters if the firmware does not act.
//   Memory (DDR and last-level cache): nobody else asks for speed under Windows, so it stayed at the boot loader's minimum (copy
//   2.6 GB/s, 350 ns; at full speed 20 GB/s, 110 ns). This driver votes for it by CPU load, in the apps RSC's request slot 0, the
//   way Android does; the power firmware takes the highest of all votes (the GPU has its own). MemMode 1 = by load (default),
//   0 = leave it alone, 2 = always MemLevel (default 9 of 0..11). Out: MemCur (level), MemSets, MemErrs.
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

// SoC max temperature in 0.1 C straight from TSENS (same sensors as nxtemp), or -1000 if none valid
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

// How busy the graphics chip is (nxgpu writes its figures once a second while there is work), 0 when it has nothing to do
static ULONG GpuLoad(HANDLE h, LONG *temp)
{
    static ULONG was;
    UNICODE_STRING s;
    union { KEY_VALUE_PARTIAL_INFORMATION k; UCHAR b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 160]; } u;
    ULONG len, *v = (ULONG *)u.k.Data, l;
    *temp = 0;
    RtlInitUnicodeString(&s, L"Stats");
    if (!h || !NT_SUCCESS(ZwQueryValueKey(h, &s, KeyValuePartialInformation, &u, sizeof(u), &len)) || u.k.DataLength < 32) return 0;
    l = v[0] == was ? 0 : v[6];
    was = v[0];
    *temp = (LONG)v[7];
    return l > 100 ? 100 : l;
}

typedef struct {
    ULONG share, shareGpu, shareSoc, shareFl[2], mode, eco, minL[2], maxL[2], fixL[2], headroom, downHoldMs, target, band, floorL, hot, period, memMode, memLevel;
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
    c->hot = RegGetD(h, L"HotC10", 1150);
    c->period = RegGetD(h, L"PeriodMs", 15);
    c->share = RegGetD(h, L"Share", 1);             // 1: heat goes to the graphics chip when that is what a game waits for
    c->shareGpu = RegGetD(h, L"ShareGpuC10", 780);  // the chip slows itself down from 90 C. CS2 is as fast with 2.0/2.4 GHz as with 3.5/4.5
    c->shareSoc = RegGetD(h, L"ShareSocC10", 860);
    c->shareFl[0] = RegGetD(h, L"ShareFloor0", 8);  // 2.0 GHz
    c->shareFl[1] = RegGetD(h, L"ShareFloor1", 6);  // 2.4 GHz
    c->memMode = RegGetD(h, L"MemMode", 1);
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
    ULONG give = 0, gl = 0, tick2 = 0;      // give: levels taken from the CPU's cap for the graphics chip
    LONG gt = 0;
    UNICODE_STRING gpuKey;
    HANDLE hg;
    ULONG mem = 99, memWant, memDown = 0, memSets = 0, memErrs = 0;
    HANDLE h;
    UNREFERENCED_PARAMETER(ctx);
    KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);   // keep governing under full user load

    h = OpenKey(&gKey, KEY_ALL_ACCESS);
    if (!h) PsTerminateSystemThread(STATUS_UNSUCCESSFUL);
    LoadCfg(h, &c);
    RtlInitUnicodeString(&gpuKey, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\nxgpu");
    hg = OpenKey(&gpuKey, KEY_READ);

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
            if (give && cap[d] > c.shareFl[d]) cap[d] = cap[d] >= c.shareFl[d] + give ? cap[d] - give : c.shareFl[d];
            if (soc >= (LONG)c.hot && cap[d] > 4) cap[d] = 4;   // last-resort failsafe, only if firmware fails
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
            memWant = c.memMode == 2 ? c.memLevel : u >= 1200 ? 9 : u >= 500 ? 7 : u >= 200 ? 5 : 1;
            if (memWant >= mem || mem == 99) memDown = 0;
            else if ((memDown += c.period) < 500) memWant = mem;
            if (memWant != mem) { memDown = 0; if (MemSet(memWant)) { mem = memWant; memSets++; } else memErrs++; }
        }

        // Games keep six or seven cores spinning at 3.5-4.5 GHz (104 C) while the picture waits for the graphics chip, which sits in the same heat
        // and slows down to 340 MHz. While a game uses the chip, the CPU gives up a level a second until both have room, and gets them back when
        // it is cooler; without work for the chip it gets them back three at a time.
        if (++tick2 % (1000 / c.period) == 0) {
            if (!hg) hg = OpenKey(&gpuKey, KEY_READ);
            gl = GpuLoad(hg, &gt);
            BOOLEAN warm = gt >= (LONG)c.shareGpu || soc >= (LONG)c.shareSoc, hot = gt >= (LONG)c.shareGpu + 70 || soc >= (LONG)c.shareSoc + 120;
            if (!c.share || gl < 50) give = give > 3 ? give - 3 : 0;
            else if (hot || (warm && gl >= 80)) { if (give < 12) give++; }          // warm: only while the chip is what the picture waits for
            else if (give && (gl < 65 || (gt < (LONG)c.shareGpu - 50 && soc < (LONG)c.shareSoc - 50))) give--;
            RegSet(h, L"Give", give); RegSet(h, L"GpuLoad", gl); RegSet(h, L"GpuC10", (ULONG)gt);
        }

        if (++ticks % (1000 / c.period) == 0) {
            LoadCfg(h, &c);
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
        if (KeWaitForSingleObject(&gStop, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS) break;
    }
    if (hg) ZwClose(hg);
    ZwClose(h);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void Unload(PDRIVER_OBJECT d)
{
    UNREFERENCED_PARAMETER(d);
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
    pa.QuadPart = 0x16520000; gRsc = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    KeInitializeEvent(&gStop, NotificationEvent, FALSE);
    st = PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
    if (NT_SUCCESS(st)) {
        ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &gThread, NULL);
        ZwClose(t);
    }
    return st;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
