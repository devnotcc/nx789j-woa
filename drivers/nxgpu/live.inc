// ---- stages 11 and 12: the GPU takes jobs from programs ------------------------------------------------------------------
// Every client (open handle) has its own GPU address space; the driver's own memory is visible to privileged accesses only.
// 11: on from load to unload, stays off after trouble. 12: on at the first job, off after some idle seconds, on again after
// a fault or hang. The client whose job did that gets "device not ready", like a lost device, until it asks for a new start
// (IO_JOIN); the unfinished jobs of all others run once more. After heat or power trouble everybody has lost the device.

#include "nxk.h"
#define IO(n)            CTL_CODE(0x8A30, 0x800 + (n), METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IO_INFO          IO(0)
#define IO_ALLOC         IO(1)
#define IO_FREE          IO(2)
#define IO_SUBMIT        IO(3)
#define IO_WAIT          IO(4)
#define IO_SUBMITN       IO(5)
#define IO_EXPORT        IO(6)
#define IO_IMPORT        IO(7)
#define IO_JOIN          IO(8)
#define IO_SPRESERVE     IO(9)
#define IO_SPRELEASE     IO(10)
#define IO_SPBIND        IO(11)
#define IO_MAP           IO(12)
#define IB_MAX           1024          // one job; Counter-Strike 2 (Vulkan) hands over 502 at once. The ring (8192 words, 4 each) has room for ~2000

typedef struct { ULONGLONG va; ULONG words, zero; } IB;

#define V_BASE           0x100000000ULL     // 8 GB of GPU addresses per client in 64 KB steps: up to 1 MB in the last 2 GB, larger ones from the front.
                                            // Mixed in 4 GB, CS:GO's 2100 small buffers left no hole for a 5 MB texture with 1.6 GB free
#define V_GB             8
#define V_STEPS          (V_GB * 16384)
#define V_SMALL          (V_STEPS - 32768)
#define ALLOC_MAX        (1024u << 20)
#define TOTAL_MAX        (7ULL << 30)       // all clients together; the phone has 12 GB, and nxdisp tells games of half of it
#define TOTAL_EASY       (5ULL << 30)       // from here on only while Windows has KEEP_MB left
#define KEEP_MB          400u
#define SMALL            (1ULL << 20)       // up to this much at a time is the Vulkan driver's own (commands, shaders): it can't go on without, so it may use what
#define KEEP_SMALL_MB    120u               // is kept back from pictures. CS2 died when a game had filled the memory (null command buffer in tu_CmdBindPipeline)
#define TOTAL_SMALL      (256ULL << 20)
#define IDLE_MS          5000
#define HANG_MS          2000
#define FENCE_VA         0x01300100u
#define FENCE_VA_BV      0x01300108u

enum { DEAD_NO, DEAD_HEAT, DEAD_POWER, DEAD_FAULT, DEAD_GMU, DEAD_HANG, DEAD_STOPPED };

struct _CLIENT;
// The pages; may be seen by several programs (one BUF each) and by the display driver
typedef struct _NXMEM MEM;
typedef struct _BUF { struct _BUF *next; struct _CLIENT *c; ULONGLONG va; ULONG size, fence; MEM *mem; PVOID user; PEPROCESS proc; } BUF;
typedef struct _CLIENT {
    struct _CLIENT *next;
    BUF *bufs;
    ULONG asid, gen, hint;
    BOOLEAN ending;
    ULONGLONG rootpa;
    ULONGLONG *root, *l2[V_GB], **l3;       // V_GB * 512 level 3 tables, made when needed
    UCHAR *used;
    struct _RANGE *ranges;                  // tiled resources, see sparse.inc
    struct _CHUNK **chunk;
    ULONGLONG *sl2[64];
    UCHAR *sused;
} CLIENT;

static KMUTEX gLock;
static KEVENT gStopEvt;
static PVOID gThread;
static PDEVICE_OBJECT gDev;
static BOOLEAN gDown = TRUE;                // hardware given back (or never taken)
static BOOLEAN gReachable;                  // the stop was not proven: free nothing the GPU was ever shown
static ULONG gDead = DEAD_STOPPED, gFence, gProgress, gFaultAddr[3];
static BOOLEAN gOnDemand, gStopped;
static BUF *gZomb;                          // freed by their program, perhaps still used by the GPU
static MEM *gMems;                          // everything allocated, for finding shared pieces by name
static CLIENT *gClients, *gCur;             // gCur: whose tables the GPU uses (NULL: only the driver's)
static UCHAR gAsids[256];
static ULONG gGen, gTrouble, gUps;
static ULONGLONG gTotal, gLastJob, gTroubleAt, gRest;       // gRest: no start before this time
static BOOLEAN gSlotUsed[NX_SLOTS];
static ULONGLONG gSince;                    // for finding hangs: the last time a job finished or there was none

static BOOLEAN Down(ULONG stage);
static ULONG gHangLog;
static void Run(ULONG stage);
static void ResetState(void);

// Who keeps the lock longest: the longest time in ms and the line that took it (registry LockMost, by the Stock thread)
static ULONG gLockDeep, gLockLine, gLockMost, gLockMostAt;
static ULONGLONG gLockT;
static ULONGLONG NowMs(void);
static void GpuLockAt(ULONG line)
{
    KeWaitForSingleObject(&gLock, Executive, KernelMode, FALSE, NULL);
    if (!gLockDeep++) { gLockLine = line; gLockT = NowMs(); }
}
static void GpuUnlock(void)
{
    if (!--gLockDeep) { ULONG ms = (ULONG)(NowMs() - gLockT); if (ms > gLockMost) { gLockMost = ms; gLockMostAt = gLockLine; } }
    KeReleaseMutex(&gLock, FALSE);
}
#define GpuLock() GpuLockAt(__LINE__)
static ULONGLONG NowMs(void)
{
    LARGE_INTEGER f, t = KeQueryPerformanceCounter(&f);
    return (ULONGLONG)t.QuadPart * 1000 / (ULONGLONG)f.QuadPart;
}

// What every job needs to run once more after a hang, by its number. NULL client: not wanted any more.
static struct { CLIENT *c; ULONG n, at; } gJob[256];
static IB gIbs[8192];                       // the ring has room for 2048 at most
static ULONG gIbAt, gTop, gReal, gDoneAt;   // gTop: newest number given out. gReal: newest number in the ring. gDoneAt: last finished before the stop
static BOOLEAN gPend;                       // the GPU is off, jobs after gDoneAt still have to run

static ULONG Done(void)                     // last finished job
{
    ULONG v;
    if (gDown) return gPend ? gDoneAt : gFence;
    __dsb(_ARM64_BARRIER_SY);
    v = *(volatile ULONG *)(gCore + C_SCRATCH + 0x100);
    __dsb(_ARM64_BARRIER_SY);
    return v == gReal ? gFence : v;         // the numbers after gReal belong to jobs left out
}

static ULONGLONG *TablePage(ULONGLONG *pa)
{
    PHYSICAL_ADDRESS lo, hi, z;
    ULONGLONG *t;
    lo.QuadPart = 0; hi.QuadPart = -1; z.QuadPart = 0;                  // any page first: that is much quicker (see PagesGet)
    t = MmAllocateContiguousNodeMemory(0x1000, lo, hi, z, PAGE_READWRITE | PAGE_WRITECOMBINE, MM_ANY_NODE_OK);
    if (t && !PaOk(MmGetPhysicalAddress(t).QuadPart)) { MmFreeContiguousMemory(t); t = NULL; }
    lo.QuadPart = RAM_LOW; hi.QuadPart = RAM_HIGH;
    if (!t) t = MmAllocateContiguousNodeMemory(0x1000, lo, hi, z, PAGE_READWRITE | PAGE_WRITECOMBINE, MM_ANY_NODE_OK);
    if (!t) return NULL;
    *pa = MmGetPhysicalAddress(t).QuadPart;
    if (!PaOk(*pa)) { MmFreeContiguousMemory(t); return NULL; }
    CleanInvalidate(t, 0x1000);
    RtlZeroMemory(t, 0x1000);
    __dsb(_ARM64_BARRIER_SY);
    return t;
}

static BOOLEAN TlbFlush(ULONG asid)
{
    __dsb(_ARM64_BARRIER_SY);
    if (gDown) return TRUE;
    Wr(S_CB(0, CB_TLBIASID), asid);
    Wr(S_CB(0, CB_TLBSYNC), 1);
    return WaitBits(S_CB(0, CB_TLBSTATUS), 1, 0, 100000);
}

static volatile ULONGLONG *PteAt(CLIENT *c, ULONGLONG va, BOOLEAN make)
{
    ULONG i = (ULONG)((va - V_BASE) >> 21);
    ULONGLONG pa;
    if (!c->l3[i]) {
        if (!make || !(c->l3[i] = TablePage(&pa))) return NULL;
        c->l2[i >> 9][i & 511] = pa | 3;
    }
    return c->l3[i] + ((va >> 12) & 511);
}

// Lock held: n pages from va on point to pfn[] (NULL: to nothing). The tables are uncached, so each is looked up once per 2 MB. 16 pages in a
// row, all aligned to 64 KB, get the "contiguous" mark: one place in the SMMU's address cache instead of 16. FALSE: no memory for a table.
#define PTE_CONT (1ULL << 52)
static BOOLEAN PtFill(CLIENT *c, ULONGLONG va, const PFN_NUMBER *pfn, ULONG n, ULONGLONG attr)
{
    for (ULONG i = 0; i < n; ) {
        ULONG at = (ULONG)(va >> 12) + i, k = min(512 - (at & 511), n - i);
        volatile ULONGLONG *p = PteAt(c, va + ((ULONGLONG)i << 12), pfn != NULL);
        if (!p) { if (pfn && i) PtFill(c, va, NULL, i, 0); return FALSE; }
        while (k) {
            ULONG g = min(16 - (at & 15), k);
            ULONGLONG a = attr;
            if (pfn && g == 16 && !(pfn[i] & 15)) {
                ULONG q;
                for (q = 1; q < 16 && pfn[i + q] == pfn[i] + q; q++) ;
                if (q == 16) a |= PTE_CONT;
            }
            for (ULONG q = 0; q < g; q++) *p++ = pfn ? ((ULONGLONG)pfn[i + q] << 12) | a : 0;
            i += g; at += g; k -= g;
        }
    }
    return TRUE;
}

static void RingSwTrouble(void), RingSwOpen(void);
// A job that hangs gets one more try: rarely (once in some minutes of CS:GO) the chip stops for good between visibility queries, with nothing wrong in
// the job. Only a second hang of the same job is the program's fault.
static ULONG gTried, gRedone;
// After a stop: who did it loses the device, the jobs of the others stay. d: last finished job, asid: whose tables were in use
static void Blame(ULONG why, ULONG d, ULONG asid)
{
    CLIENT *g = NULL;
    ULONG f;
    gPend = FALSE; gDoneAt = d; gFence = gTop;
    if (why == DEAD_STOPPED) return;
    if (!gOnDemand || why == DEAD_HEAT || why == DEAD_POWER || NowMs() < gRest) { gGen++; return; }
    if (why == DEAD_FAULT) for (g = gClients; g && g->asid != asid; g = g->next) ;
    if (why == DEAD_FAULT || why == DEAD_HANG)
        for (f = d + 1; !g && (LONG)(gTop - f) >= 0; f++) g = gJob[f & 255].c;
    if (why == DEAD_HANG && g && gTried != d + 1) { gTried = d + 1; SetDw(L"Redone", ++gRedone); g = NULL; }
    if (g) g->gen = gGen - 1;
    SetDw(L"Blamed", g ? g->asid : 0);
    for (f = d + 1; (LONG)(gTop - f) >= 0; f++) {
        if (gJob[f & 255].c == g) gJob[f & 255].c = NULL;
        if (gJob[f & 255].c) gPend = TRUE;
    }
}
static void DropAll(void) { if (gPend) { gPend = FALSE; gGen++; } }      // no second run possible: everybody has lost the device

static void HangSave(void);
// Something is wrong: everything off at once. Called with the lock held.
static void Kill(ULONG why)
{
    ULONG d, asid;
    if (gDown) return;
    d = Done(); asid = Rd(S_CB(0, CB_TTBR0 + 4)) >> 16;
    if (why == DEAD_HANG) HangSave();
    BbSet(5, why); BbSet(6, 1); BbSet(12, BbUs()); BbSet(8, Done());
    gFaultAddr[0] = Rd(S_CB(0, CB_FSR)); gFaultAddr[1] = Rd(S_CB(0, CB_FAR)); gFaultAddr[2] = Rd(S_CB(0, CB_FAR + 4));
    if (why == DEAD_FAULT || why == DEAD_HANG) gCoreHung = TRUE;
    if (gCoreHung && why != DEAD_STOPPED) RingSwTrouble();
    if (why != DEAD_STOPPED) {              // the last eight real stops: ms, why, status, address, tables in use, jobs
        static ULONG n, k[8][8];
        ULONG *e = k[n++ & 7];
        e[0] = (ULONG)NowMs(); e[1] = why; e[2] = gFaultAddr[0]; e[3] = gFaultAddr[1]; e[4] = gFaultAddr[2];
        e[5] = Rd(S_CB(0, CB_TTBR0 + 4)) >> 16; e[6] = gFence; e[7] = Done();
        Set(L"Stops", REG_BINARY, k, sizeof(k)); SetDw(L"StopsN", n);
    }
    gDead = why;
    if (why != DEAD_STOPPED) {
        if (NowMs() - gTroubleAt > 60000) gTrouble = 0;
        gTroubleAt = NowMs();
        if (!gOnDemand) gStopped = TRUE;
        else if (++gTrouble >= 8) { gRest = NowMs() + 15000; gTrouble = 4; }     // over and over: some time off
    }
    SetDw(L"Dead", why);
    Set(L"DeadFault", REG_BINARY, gFaultAddr, sizeof(gFaultAddr));
    BbSet(6, 2);
    if (!Down(11)) gStopped = TRUE;
    Blame(why, d, asid);
    BbSet(6, 3); BbSet(13, BbUs());
}

static void Reap(void);
static ULONG HangMs(void);

static ULONG gMinBus, gBusNow, gLoad, gMinSpeed = 1, gMaxSpeed = ARRAYSIZE(kMHz) - 1, gTempNow, gCap = ARRAYSIZE(kMHz) - 1, gBattCap = ARRAYSIZE(kMHz) - 1;
static LONG gHeatSet = 1100, gHeat = 1100;  // 0.1 C the chip may reach before it gets slower: the same 110 C as in Android's kernel (tj_cfg in the device tree)

static ULONG HangMs(void) { return kMHz[gSpeed] < 600 ? HANG_MS + 1000 : HANG_MS; }     // for one job; a hot phone is slower

static void SetSpeed(ULONG i)
{
    ULONG v[4] = { 0, 1, i, max(kBusOf[i], gMinBus) };
    if ((i == gSpeed && v[3] == gBusNow) || gDown) return;
    gAnsN = 0;
    if (HfiSend(30, v, 4)) { gSpeed = i; gBusNow = v[3]; SetDw(L"BusNow", v[3]); } else Kill(DEAD_GMU);
}

// Every 20 ms: speed after load; at gHeat one step less every 100 ms until it holds, one more again every 300 ms from 3 C below. Lock held, GPU on.
static void Govern(LONG temp)
{
    static ULONG last, calm, hot, cool;
    static ULONGLONG at;
    LARGE_INTEGER f, t = KeQueryPerformanceCounter(&f);
    ULONG c = Rd(PWRC_LO0), want = gSpeed, us;
    us = (ULONG)((t.QuadPart - at) * 1000000 / f.QuadPart);
    if (us < 5000) return;
    if (us < 1000000) {
        gLoad = (ULONG)((ULONGLONG)(c - last) * 1000 / 192 / us);
        if (gLoad > 100) gLoad = 100;
        if (gLoad > 80) { want = gSpeed < 5 ? 7 : gSpeed + 2; calm = 0; }
        else if (gLoad < 45) { if (++calm >= 4) { want = gSpeed - 1; calm = 2; } }
        else calm = 0;
    }
    last = c; at = t.QuadPart;
    if (gCap > gMaxSpeed) gCap = gMaxSpeed;
    if (temp >= gHeat) {
        cool = 0;
        if (temp >= gHeat + 60) { gCap = min(gCap, gSpeed); gCap = gCap > 3 ? gCap - 3 : 1; hot = 0; }
        else if (++hot >= 5) { gCap = min(gCap, gSpeed); if (gCap > 1) gCap--; hot = 0; }
    } else {
        hot = 0;
        if (temp >= gHeat - 30) cool = 0;
        else if (++cool >= 15) { if (gCap < gMaxSpeed) gCap++; cool = 0; }
    }
    if (want < gMinSpeed) want = gMinSpeed;
    if (want > gCap) want = gCap;
    if (want > gBattCap) want = gBattCap;
    if (want < 1) want = 1;
    SetSpeed(want);
}

// Lock held. TRUE if the GPU is on afterwards.
static BOOLEAN gFaultStop;                  // registry FaultStop: a stray access costs the program its device, as before 7.15
static void Replay(void);
static BOOLEAN PowerUp(void)
{
    if (!gDown) return TRUE;
    if (!gOnDemand || gStopped || gReachable) return FALSE;
    if (NowMs() < gRest) return FALSE;
    BbSet(14, 1); BbSet(15, BbUs());
    ResetState();
    Run(11);
    BbSet(14, 2); BbSet(16, BbUs());
    if (gDown) return FALSE;
    gMinSpeed = GetDw(L"MinSpeed", 1); gMaxSpeed = GetDw(L"MaxSpeed", ARRAYSIZE(kMHz) - 1);
    gHeatSet = (LONG)GetDw(L"HeatLimit", 1100); if (gHeatSet < 500 || gHeatSet > 1100) gHeatSet = 1100;
    gFaultStop = GetDw(L"FaultStop", 0) != 0;
    gHangLog = GetDw(L"HangLog", 0);
    gWide = GetDw(L"Wide", 1);
    gBusNow = START_BUS;
    gMinBus = GetDw(L"MinBus", 0); if (gMinBus > 11) gMinBus = 11;
    if (gMaxSpeed < 1 || gMaxSpeed >= ARRAYSIZE(kMHz)) gMaxSpeed = 1;
    if (gMinSpeed < 1 || gMinSpeed > gMaxSpeed) gMinSpeed = 1;
    SetSpeed(gMinSpeed);
    if (gDown) return FALSE;
    RingSwOpen();
    SetDw(L"Ups", ++gUps);
    gLastJob = NowMs();
    gSince = NowMs();
    Replay();
    return !gDown;
}

static NTSTATUS SubmitRaw(CLIENT *c, const IB *ib, ULONG n, ULONG f);
static void Replay(void)                    // lock held, GPU just switched on: what the others had waiting when it stopped
{
    static ULONG again;
    ULONG f = gDoneAt + 1;
    gReal = gFence;
    if (!gPend) return;
    gPend = FALSE;
    gFence = gReal = gDoneAt;
    for (; (LONG)(gTop - f) >= 0; f++) {
        if (!gJob[f & 255].c) continue;
        if (!NT_SUCCESS(SubmitRaw(gJob[f & 255].c, gIbs + gJob[f & 255].at, gJob[f & 255].n, f))) { Kill(DEAD_HANG); return; }
        again++;
    }
    gFence = gTop;
    SetDw(L"Again", again);
}

// Lock held, GPU on. TRUE if the core's SMMU reports something that must stop the GPU. An access to an address without memory was
// cut off by the SMMU and harmed nobody: it is noted and work goes on, as on Linux. If the job hangs from it, Watch stops it.
static BOOLEAN BadFault(void)
{
    static ULONG n, k[8][8];
    ULONG f = Rd(S_CB(0, CB_FSR)), *e;
    if (!(f & FSR_ALL)) return FALSE;
    if (gFaultStop || (f & (FSR_ALL & ~0x8000000Eu))) return TRUE;      // stalled, or not just translation, access flag, permission
    e = k[n++ & 7];
    e[0] = (ULONG)NowMs(); e[1] = f; e[2] = Rd(S_CB(0, CB_FAR)); e[3] = Rd(S_CB(0, CB_FAR + 4));
    e[4] = Rd(S_CB(0, CB_FSYNR0)); e[5] = Rd(S_CB(0, CB_TTBR0 + 4)) >> 16; e[6] = gFence; e[7] = Done();
    Wr(S_CB(0, CB_FSR), f);
    if (n <= 64 || !(n & 1023)) { Set(L"Stray", REG_BINARY, k, sizeof(k)); SetDw(L"StrayN", n); }
    return FALSE;
}

// The same job for 300 ms, command reader and memory cache busy, no drawing or computing, and neither command reader moves: it never will again.
// Lock held, GPU on, every 20 ms.
static BOOLEAN Stuck(ULONG d)
{
    static ULONG was[8], job;
    static ULONGLONG since;
    ULONG n[8], ap;
    if (d == gFence || NowMs() - gSince < 60 || gTried == d + 1) { job = 0; return FALSE; }
    n[0] = Rd(GPUR(0x12)); n[1] = Rd(GPUR(0x806));
    if ((n[0] & 0x1BC0) || (n[0] & 0x404) != 0x404) { job = 0; return FALSE; }      // HLSQ, VSC, VPC, PC, CMP, DCMP; UCHE, CP
    ap = Rd(GPUR(0x81C));
    for (ULONG p = 0; p < 2; p++) {
        Wr(GPUR(0x81C), (p + 1) << 12);
        n[2 + 3 * p] = Rd(GPUR(0x902)); n[3 + 3 * p] = Rd(GPUR(0x906)); n[4 + 3 * p] = Rd(GPUR(0x904));
    }
    Wr(GPUR(0x81C), ap);
    if (job != d + 1 || RtlCompareMemory(n, was, sizeof(n)) != sizeof(n)) { job = d + 1; since = NowMs(); RtlCopyMemory(was, n, sizeof(n)); return FALSE; }
    return NowMs() - since >= 300;
}

static ULONG gBigN, gPageN, gSlowN;                 // memory: pieces used, pages set aside, slow searches
static void Stats(void);
static void Batt(void);
static VOID Watch(PVOID ctx)
{
    LARGE_INTEGER t;
    ULONG last = 0;
    UNREFERENCED_PARAMETER(ctx);
    t.QuadPart = -200000;                   // 20 ms
    while (KeWaitForSingleObject(&gStopEvt, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT) {
        BbSet(4, BbUs());
        GpuLock();
        BbSet(11, BbUs());
        if (!gDown) {
            ULONG d = Done();
            if (d != last || d == gFence) { last = d; gSince = NowMs(); }
            LONG temp = GpuTemp(1);
            gTempNow = (ULONG)temp;
            if (temp >= TEMP_STOP) Kill(DEAD_HEAT);
            else if (!(Rd(GX_GDSCR) & B(31))) Kill(DEAD_POWER);
            else if (BadFault()) Kill(DEAD_FAULT);
            else if ((Rd(GMU_INIT_RESULT) & 0xE00) || (Rd(S_CB(GMU_CTX, CB_FSR)) & FSR_ALL)) Kill(DEAD_GMU);
            else if (NowMs() - gSince > HangMs() || Stuck(d)) Kill(DEAD_HANG);
            else if (gOnDemand && d == gFence && NowMs() - gLastJob > IDLE_MS) Kill(DEAD_STOPPED);
            else Govern(temp);
        }
        if (gDown && gPend) {               // others were waiting: on again at once
            static ULONG bad;
            if (PowerUp()) bad = 0;
            else if (gStopped || gReachable || NowMs() < gRest || ++bad >= 5) { bad = 0; DropAll(); }
            last = Done(); gSince = NowMs();
        }
        if (gDown) gSince = NowMs();         // a job after the next power up starts from here
        Reap();
        GpuUnlock();
        Stats();
        Batt();
        t.QuadPart = gDown && !gPend ? -1000000 : -200000;     // switched off and nobody waiting: ten looks a second are plenty
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static BOOLEAN Faulted(void)                // noticed at once, so that the program that did it gets the blame
{
    if (gDown || !BadFault()) return FALSE;
    Kill(DEAD_FAULT);
    return TRUE;
}

// Waits for every job so far; if the GPU does not get there it is switched off, so afterwards nothing uses client memory.
static void Quiet(void)
{
    ULONGLONG t0 = NowMs();
    ULONG was = Done();
    LARGE_INTEGER t;
    t.QuadPart = -10000;
    for (ULONG k = 0; !gDown && Done() != gFence; k++) {
        if (Done() != was) { was = Done(); t0 = NowMs(); }              // each job has its own time
        if (NowMs() - t0 > HangMs()) { Kill(DEAD_HANG); break; }
        if (k < 100) KeStallExecutionProcessor(10); else KeDelayExecutionThread(KernelMode, FALSE, &t);
    }
    Faulted();
}

// Within a range Windows searches page by page (16 MB: 25 ms and more); out of all memory it hands out free pages at once, mostly contiguous. So: take
// pieces of any memory and build a page list of our own from those pages the GPU may use (PaOk). The pieces stay as Windows made them (never exchange
// pages between them); they hang on the list's Next until PagesFree. Up to a quarter of a piece may go unused; worse ones are held until the
// search is over, since what is put back first comes first again.
static void PagesFree(PMDL m)
{
    PMDL p = m->Next, n;
    if (!p) { MmFreePagesFromMdl(m); ExFreePool(m); return; }
    IoFreeMdl(m);
    for (; p; p = n) { n = p->Next; p->Next = NULL; MmFreePagesFromMdl(p); ExFreePool(p); }
}
static PMDL PagesAny(BOOLEAN ranged, SIZE_T size, MEMORY_CACHING_TYPE ct, ULONG flags)
{
    PHYSICAL_ADDRESS lo, hi, z;
    PMDL m;
    lo.QuadPart = ranged ? RAM_LOW : 0; hi.QuadPart = ranged ? RAM_HIGH : -1; z.QuadPart = 0;
    m = MmAllocatePagesForMdlEx(lo, hi, z, size, ct, flags);
    if (m && !MmGetMdlByteCount(m)) { ExFreePool(m); m = NULL; }
    if (m) m->Next = NULL;
    return m;
}
#define PIECE 512u                          // pages
// Finding memory can take Windows 20 ms and, for 256 MB, a second; a game stands still meanwhile. So a thread of its own keeps some ready while programs
// ask for memory: the sizes games ask for again and again, and 2 MB pieces for everything larger. Given back 20 s after the last request, or
// when Windows is short of memory. What is freed goes back to Windows from there too.
static const struct { ULONG size; BOOLEAN cached; ULONG want; } kStock[] = { { 0x4000, FALSE, 40 }, { 0x20000, FALSE, 40 }, { 0x8000, FALSE, 16 }, { 0x2000, FALSE, 8 }, { 0x10000, FALSE, 8 },
    { PIECE << 12, FALSE, 40 }, { 0x1000000, TRUE, 2 },
    { 0x20000, TRUE, 40 }, { 0x4000, TRUE, 24 }, { 0x8000, TRUE, 8 } };    // commands of 32-bit programs (7.42)
static PMDL gStock[ARRAYSIZE(kStock)][40];
static ULONG gStockN[ARRAYSIZE(kStock)], gHits, gLate, gNewUs, gNewMost, gShortN, gVaN, gFullN;
static volatile ULONG gFreeMb = 0xFFFFFFFF;       // as the Stock thread saw it, at most a second ago
static FAST_MUTEX gStockLock;
static KEVENT gStockEvt;
static PVOID gStockThread;
static MEM *gOld;                           // freed, on the way back to Windows; under GpuLock
static ULONGLONG gLastNew, gShortAt;         // gShortAt: a request could not be met; everything kept aside goes back to Windows then

// About 1.1 GB of Windows' memory is not for the GPU (PaOk). What is given back comes first next time, so every search met the same pages again and
// spent most of its time on them. So they stay aside while programs ask for memory: up to 512 MB, and only while Windows has plenty (Stock).
#define PARK_MAX 0x20000u                   // pages
static PMDL gPark, gParkOut;                // aside; to be given back by the Stock thread. Under gStockLock
static ULONG gParkN, gParkMost;
static BOOLEAN gParkOk;
static void Park(PMDL m)
{
    ULONG n = MmGetMdlByteCount(m) >> 12;
    if (!gStockThread) { MmFreePagesFromMdl(m); ExFreePool(m); return; }
    ExAcquireFastMutex(&gStockLock);
    if (gParkOk && gParkN + n <= PARK_MAX) { m->Next = gPark; gPark = m; gParkN += n; if (gParkN > gParkMost) gParkMost = gParkN; }
    else { m->Next = gParkOut; gParkOut = m; }
    ExReleaseFastMutex(&gStockLock);
}
static void ParkFree(BOOLEAN all)
{
    PMDL a, b = NULL, n;
    ExAcquireFastMutex(&gStockLock);
    a = gParkOut; gParkOut = NULL;
    if (all) { b = gPark; gPark = NULL; gParkN = 0; }
    ExReleaseFastMutex(&gStockLock);
    for (; a; a = n) { n = a->Next; a->Next = NULL; MmFreePagesFromMdl(a); ExFreePool(a); }
    for (; b; b = n) { n = b->Next; b->Next = NULL; MmFreePagesFromMdl(b); ExFreePool(b); }
}
NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG, PVOID, ULONG, PULONG);
static ULONG FreeMb(void)                   // memory Windows can hand out
{
    static ULONG b[256];                    // SYSTEM_PERFORMANCE_INFORMATION; AvailablePages is at 44. Only the Stock thread comes here
    ULONG n = 0;
    ZwQuerySystemInformation(2, b, sizeof(b), &n);
    return n >= 48 ? b[11] >> 8 : 0;
}

static PMDL StockTake(ULONGLONG size, BOOLEAN cached)
{
    PMDL m = NULL;
    for (ULONG i = 0; i < ARRAYSIZE(kStock); i++) {
        if (kStock[i].size != size || kStock[i].cached != cached) continue;
        ExAcquireFastMutex(&gStockLock);
        if (gStockN[i]) m = gStock[i][--gStockN[i]];
        ExReleaseFastMutex(&gStockLock);
        if (m) { gHits++; KeSetEvent(&gStockEvt, 0, FALSE); } else gLate++;
        break;
    }
    return m;
}
// Pages come as they are, since many of them go straight back; only what is kept is wiped, here. Nothing of it may be left in a CPU cache unless cached.
static BOOLEAN PagesWipe(PMDL m, ULONGLONG size, BOOLEAN cached)
{
    PVOID k = MmMapLockedPagesSpecifyCache(m, KernelMode, cached ? MmCached : MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
    if (!k) return FALSE;
    if (!cached) CleanInvalidate(k, (SIZE_T)size);
    RtlZeroMemory(k, (SIZE_T)size);
    __dsb(_ARM64_BARRIER_SY);
    MmUnmapLockedPages(k, m);
    return TRUE;
}
static PMDL PagesGet(ULONGLONG size, MEMORY_CACHING_TYPE ct, BOOLEAN *clean)    // clean: may come from the stock; tells whether all of it did
{
    ULONG n = (ULONG)(size >> 12), at = 0, left = n, hole = 0, miss = 0, aside = 0;
    PMDL all = NULL, held = NULL, m;
    PPFN_NUMBER p = NULL, q;
    BOOLEAN stock = clean != NULL;
    if (clean) {
        *clean = TRUE;
        if ((m = StockTake(size, ct == MmCached))) return m;
    }
    while (left) {
        if (stock && ct != MmCached && size > PIECE << 12 && at + PIECE <= n) {
            if (!(m = StockTake(PIECE << 12, FALSE))) { stock = FALSE; continue; }
            if (!all) {
                all = IoAllocateMdl(NULL, (ULONG)size, FALSE, FALSE, NULL);
                if (!all) { PagesFree(m); goto fail; }
                all->Next = NULL; all->MdlFlags |= MDL_PAGES_LOCKED;
                p = MmGetMdlPfnArray(all);
                RtlZeroMemory(p, n * sizeof(*p));
            }
            RtlCopyMemory(p + at, MmGetMdlPfnArray(m), PIECE * sizeof(*p));
            at += PIECE; left -= PIECE;
            if (m->Next) { PMDL kids = m->Next; IoFreeMdl(m); m = kids; }      // a list of our own: only its pieces count
            { PMDL e = m; while (e->Next) e = e->Next; e->Next = all->Next; all->Next = m; }
            continue;
        }
        if (clean) *clean = FALSE;
        BOOLEAN tail = at >= n, ranged = aside > 0x20000;               // 512 MB of others seen: ask for the range after all
        ULONG want = tail ? min(left, PIECE) : min(n - at, PIECE), have, good = 0;
        if (miss > 3 && !ranged) {                                      // a large area we can not use: get past it quicker
            ULONG b = min(256u << min(miss - 4, 6), 0x4000);
            m = PagesAny(FALSE, (SIZE_T)b << 12, MmCached, MM_DONT_ZERO_ALLOCATION | MM_ALLOCATE_PREFER_CONTIGUOUS);
            if (!m) aside = 0x20001; else { aside += MmGetMdlByteCount(m) >> 12; m->Next = held; held = m; }
        }
        m = PagesAny(ranged, (SIZE_T)want << 12, ct, MM_DONT_ZERO_ALLOCATION | (ranged ? 0 : MM_ALLOCATE_PREFER_CONTIGUOUS));
        if (!m) { if (ranged) goto fail; aside = 0x20001; continue; }
        if (ranged) gSlowN++;
        q = MmGetMdlPfnArray(m); have = MmGetMdlByteCount(m) >> 12;
        for (ULONG k = 0; k < have; k++) good += PaOk((ULONGLONG)q[k] << 12);
        if (good == n) { all = m; goto done; }                          // one piece, all of it good
        if (good * 4 < want * 3 && !(tail && good * 4 >= have * 3)) {
            if (ranged && !good) { m->Next = held; held = m; goto fail; }
            if (!ranged) { miss++; aside += have; gPageN += have; m->Next = held; held = m; continue; }
        }
        if (!all) {
            all = IoAllocateMdl(NULL, (ULONG)size, FALSE, FALSE, NULL);
            if (!all) { m->Next = held; held = m; goto fail; }
            all->Next = NULL; all->MdlFlags |= MDL_PAGES_LOCKED;
            p = MmGetMdlPfnArray(all);
            RtlZeroMemory(p, n * sizeof(*p));
        }
        for (ULONG k = 0; k < have; k++) {
            if (!PaOk((ULONGLONG)q[k] << 12)) continue;
            if (!tail) p[at + k] = q[k];                                // in its place, so that contiguous pages stay so
            else { while (hole < n && p[hole]) hole++; if (hole == n) break; p[hole] = q[k]; }
            left--;
        }
        if (!tail) at += want;
        m->Next = all->Next; all->Next = m;
        gBigN++; miss = 0;
    }
done:
    while ((m = held) != NULL) { held = m->Next; m->Next = NULL; Park(m); }
    return all;
fail:
    if (all) { if (all->Next) PagesFree(all); else IoFreeMdl(all); all = NULL; }
    goto done;
}

static void MemPut(MEM *m)                  // lock held
{
    MEM **pp;
    if (--m->refs) return;
    for (pp = &gMems; *pp; pp = &(*pp)->next) if (*pp == m) { *pp = m->next; break; }
    if (!m->slot) gTotal -= m->size;
    if (m->kva) MmUnmapLockedPages(m->kva, m->mdl);
    if (m->slot && !m->leak) {
        gSlotUsed[m->slot - 1] = FALSE;
        IoFreeMdl(m->mdl);
        ExFreePoolWithTag(m, 'gPxN');
        return;
    }
    if (m->leak) return;                    // the GPU was shown these pages and never proven to be off: never reuse them
    if (!gStockThread) { PagesFree(m->mdl); ExFreePoolWithTag(m, 'gPxN'); return; }
    m->next = gOld; gOld = m;               // giving a lot of memory back takes long too: not while everybody waits for the lock
    KeSetEvent(&gStockEvt, 0, FALSE);
}

static void OldFree(void)                   // lock not held
{
    MEM *m, *n;
    GpuLock(); m = gOld; gOld = NULL; GpuUnlock();
    for (; m; m = n) { n = m->next; PagesFree(m->mdl); ExFreePoolWithTag(m, 'gPxN'); }
}
static void StockFree(void)
{
    for (ULONG i = 0; i < ARRAYSIZE(kStock); i++) for (;;) {
        PMDL m = NULL;
        ExAcquireFastMutex(&gStockLock);
        if (gStockN[i]) m = gStock[i][--gStockN[i]];
        ExReleaseFastMutex(&gStockLock);
        if (!m) break;
        PagesFree(m);
    }
}
#include "hang.inc"

static VOID Stock(PVOID ctx)
{
    UNICODE_STRING nm;
    HANDLE h = NULL;
    PKEVENT low;
    PVOID w[2] = { &gStopEvt, &gStockEvt };
    LARGE_INTEGER t;
    UNREFERENCED_PARAMETER(ctx);
    RtlInitUnicodeString(&nm, L"\\KernelObjects\\LowMemoryCondition");
    low = IoCreateNotificationEvent(&nm, &h);
    t.QuadPart = -10000000;                 // 1 s
    while (KeWaitForMultipleObjects(2, w, WaitAny, Executive, KernelMode, FALSE, &t, NULL) != STATUS_WAIT_0) {
        BOOLEAN more = TRUE, idle;
        ULONG mb;
        OldFree();
        HangWrite();
        Who();
        gFreeMb = mb = FreeMb();
        { static ULONG was; ULONG v[4] = { gLockMost, gLockMostAt, gNewMost / 1000, mb }; if (gLockMost != was) { was = gLockMost; Set(L"LockMost", REG_BINARY, v, sizeof(v)); } }
        idle = !gLastNew || NowMs() - gLastNew > 20000 || (gShortAt && NowMs() - gShortAt < 5000) || (low && KeReadStateEvent(low));
        gParkOk = !idle && mb > (gParkOk ? 640u : 1024u);
        ParkFree(!gParkOk);
        if (idle) { StockFree(); continue; }
        while (more && !KeReadStateEvent(&gStopEvt)) {
            more = FALSE;
            for (ULONG i = 0; i < ARRAYSIZE(kStock); i++) {
                MEMORY_CACHING_TYPE ct = kStock[i].cached ? MmCached : MmWriteCombined;
                PMDL m;
                BOOLEAN ok = TRUE;
                PPFN_NUMBER p;
                if (gStockN[i] >= kStock[i].want) continue;        // only this thread adds
                m = PagesGet(kStock[i].size, ct, NULL);
                if (!m) continue;
                p = MmGetMdlPfnArray(m);
                if (MmGetMdlByteCount(m) != kStock[i].size) ok = FALSE;
                for (ULONG k = 0; ok && k < kStock[i].size >> 12; k++) ok = PaOk((ULONGLONG)p[k] << 12);
                if (!ok || !PagesWipe(m, kStock[i].size, kStock[i].cached)) { PagesFree(m); continue; }
                ExAcquireFastMutex(&gStockLock);
                gStock[i][gStockN[i]++] = m;
                ExReleaseFastMutex(&gStockLock);
                more = TRUE;
            }
            if (low && KeReadStateEvent(low)) more = FALSE;
            if (gOld) OldFree();
        }
        ParkFree(FALSE);
    }
    gParkOk = FALSE;
    OldFree(); StockFree(); ParkFree(TRUE);
    if (h) ZwClose(h);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void Detach(BUF *b)                  // the program's own view goes at once
{
    KAPC_STATE as;
    BOOLEAN other = b->proc != PsGetCurrentProcess();
    if (b->user) {
        if (other) KeStackAttachProcess(b->proc, &as);
        MmUnmapLockedPages(b->user, b->mem->mdl);
        if (other) KeUnstackDetachProcess(&as);
    }
    b->user = NULL;
    ObDereferenceObject(b->proc);
    b->proc = NULL;
}

static void SpReap(void);
static void Reap(void)                      // lock held: gives back what no job uses any more
{
    BUF **pp, *b, *ready = NULL;
    UCHAR flush[256] = { 0 };
    ULONG d;
    SpReap();
    if (!gZomb) return;
    d = Done();
    for (pp = &gZomb; (b = *pp) != NULL; ) {
        if ((LONG)(d - b->fence) < 0 && !(gDown && b->c->ending)) { pp = &b->next; continue; }
        *pp = b->next;
        b->next = ready; ready = b;
        PtFill(b->c, b->va, NULL, b->size >> 12, 0);
        flush[b->c->asid] = 1;
    }
    for (ULONG i = 1; i < 256; i++) if (flush[i] && !TlbFlush(i)) Kill(DEAD_HANG);
    while ((b = ready) != NULL) {
        ready = b->next;
        for (ULONG i = 0, at = (ULONG)((b->va - V_BASE) >> 16); i < ((b->size + 0xFFFF) >> 16) + 1; i++) b->c->used[at + i] = 0;
        if (gReachable) b->mem->leak = TRUE;
        MemPut(b->mem);
        ExFreePoolWithTag(b, 'gPxN');
    }
}

static void BufFree(BUF *b)                 // lock held, b already off its list
{
    Detach(b);
    b->fence = gFence;
    b->next = gZomb; gZomb = b;
    if (gDown || Done() == gFence) Reap();
}

// cached: ordinary CPU memory; the GPU snoops the CPU caches (memory type 1, inner shareable), so no cache care is needed
static MEM *MemNew(ULONGLONG size, BOOLEAN cached)      // one reference for the caller; lock not held
{
    MEMORY_CACHING_TYPE ct = cached ? MmCached : MmWriteCombined;
    PPFN_NUMBER pfn;
    BOOLEAN clean;
    ULONG us = BbUs();
    MEM *m;
    if (!size || size > ALLOC_MAX) return NULL;
    gLastNew = NowMs();
    if (size >= 512u << 10) size = (size + 0xFFFF) & ~0xFFFFULL;
    if (size > ALLOC_MAX) size = ALLOC_MAX;
    size = (size + 0xFFF) & ~0xFFFULL;
    m = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*m), 'gPxN');
    if (!m) return NULL;
    m->size = (ULONG)size; m->cached = cached; m->refs = 1;
    GpuLock();
    if (gTotal + size > TOTAL_MAX && gZomb) { Quiet(); Reap(); }
    if (gTotal + size > TOTAL_MAX + (size <= SMALL ? TOTAL_SMALL : 0) || (gTotal + size > TOTAL_EASY && gFreeMb < (size <= SMALL ? KEEP_SMALL_MB : KEEP_MB))) { gFullN++; GpuUnlock(); ExFreePoolWithTag(m, 'gPxN'); return NULL; }
    gTotal += size;
    { ULONG mb = (ULONG)((size + 0xFFFFF) >> 20), f = gFreeMb; if (size >= 1u << 20) gFreeMb = f > mb ? f - mb : 0; }     // a program can take 1 GB before the next look
    GpuUnlock();
    m->mdl = PagesGet(size, ct, &clean);
    if (!m->mdl) { OldFree(); m->mdl = PagesGet(size, ct, &clean); }
    if (!m->mdl || MmGetMdlByteCount(m->mdl) != size) goto fail;
    pfn = MmGetMdlPfnArray(m->mdl);
    for (ULONG i = 0; i < size >> 12; i++) if (!PaOk((ULONGLONG)pfn[i] << 12)) goto fail;
    if (!clean && !PagesWipe(m->mdl, size, cached)) goto fail;
    us = BbUs() - us; gNewUs += us; if (us > gNewMost) gNewMost = us;
    GpuLock();
    m->next = gMems; gMems = m;
    GpuUnlock();
    return m;
fail:
    gShortAt = NowMs(); gShortN++;
    if (gStockThread) KeSetEvent(&gStockEvt, 0, FALSE);
    if (m->mdl) PagesFree(m->mdl);
    ExFreePoolWithTag(m, 'gPxN');
    GpuLock(); gTotal -= size; GpuUnlock();
    return NULL;
}

static MEM *MemSlot(void)                   // a free part of the screen's memory; one reference for the caller; lock not held
{
    MEM *m = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*m), 'gPxN');
    ULONG i;
    if (!m) return NULL;
    m->size = NX_SLOT_SIZE; m->refs = 1;
    m->mdl = IoAllocateMdl(NULL, NX_SLOT_SIZE, FALSE, FALSE, NULL);
    GpuLock();
    for (i = 0; i < NX_SLOTS && gSlotUsed[i]; i++) ;
    if (!m->mdl || i == NX_SLOTS) {
        GpuUnlock();
        if (m->mdl) IoFreeMdl(m->mdl);
        ExFreePoolWithTag(m, 'gPxN');
        return NULL;
    }
    for (ULONG k = 0; k < NX_SLOT_SIZE >> 12; k++) MmGetMdlPfnArray(m->mdl)[k] = (PFN_NUMBER)((NX_SLOT_BASE + (ULONGLONG)i * NX_SLOT_SIZE) >> 12) + k;
    m->mdl->MdlFlags |= MDL_PAGES_LOCKED | MDL_IO_SPACE;
    m->kva = MmMapLockedPagesSpecifyCache(m->mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
    if (!m->kva) { GpuUnlock(); IoFreeMdl(m->mdl); ExFreePoolWithTag(m, 'gPxN'); return NULL; }
    RtlZeroMemory(m->kva, NX_SLOT_SIZE);    // nobody gets to see what was on the screen before
    gSlotUsed[i] = TRUE;
    m->slot = i + 1;
    m->next = gMems; gMems = m;
    GpuUnlock();
    return m;
}

// Every view of m, the GPU's and the programs', goes over to other pages. Lock held, GPU at rest, contents already there.
static void MemMove(MEM *m, PMDL mdl, BOOLEAN cached, ULONG slot, UCHAR *flush)
{
    ULONGLONG attr = (1ULL << 6) | (1ULL << 10) | (1ULL << 11) | 3 | (cached ? (1ULL << 2) | (3ULL << 8) : (2ULL << 8));
    PPFN_NUMBER pfn = MmGetMdlPfnArray(mdl);
    if (m->kva) { MmUnmapLockedPages(m->kva, m->mdl); m->kva = NULL; }
    for (CLIENT *c = gClients; c; c = c->next) for (BUF *b = c->bufs; b; b = b->next) if (b->mem == m) {
        PtFill(c, b->va, pfn, b->size >> 12, attr);
        flush[c->asid] = 1;
        if (b->user) {
            KAPC_STATE as;
            PVOID at = b->user;
            KeStackAttachProcess(b->proc, &as);
            MmUnmapLockedPages(at, m->mdl);
            __try {
                b->user = MmMapLockedPagesSpecifyCache(mdl, UserMode, cached ? MmCached : MmWriteCombined, at, FALSE, NormalPagePriority | MdlMappingNoExecute);
            } __except (EXCEPTION_EXECUTE_HANDLER) { b->user = NULL; }
            KeUnstackDetachProcess(&as);
        }
    }
    m->mdl = mdl; m->cached = cached; m->slot = slot;
}
static BOOLEAN NTAPI KTake(MEM *a, ULONG slot)
{
    UCHAR flush[256] = { 0 };
    MEM *v, *spare = NULL;
    PMDL to = NULL, old;
    PVOID from, k;
    BOOLEAN ok = FALSE, was;
    if (slot >= NX_SLOTS || (a && a->size > NX_SLOT_SIZE)) return FALSE;
    if (!a && !gSlotUsed[slot]) return TRUE;
    if (gSlotUsed[slot] && !(spare = MemNew(NX_SLOT_SIZE, TRUE))) return FALSE;
    if (a && !(to = IoAllocateMdl(NULL, a->size, FALSE, FALSE, NULL))) goto out;
    BbSet(10, 1); BbSet(17, BbUs());
    GpuLock();
    BbSet(10, 2);
    Quiet();
    BbSet(10, 3);
    Reap();
    for (v = gMems; v && v->slot != slot + 1; v = v->next) ;
    if (gReachable || gZomb || (a && (a->slot || a->leak || a->bound)) || (v && (v->leak || !spare || v->size != NX_SLOT_SIZE)) || (!v && gSlotUsed[slot])) goto unlock;
    if (v) {                                // out of the screen's memory
        from = v->kva ? v->kva : (v->kva = MmMapLockedPagesSpecifyCache(v->mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute));
        k = MmMapLockedPagesSpecifyCache(spare->mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
        if (!from || !k) { if (k) MmUnmapLockedPages(k, spare->mdl); goto unlock; }
        RtlCopyMemory(k, from, NX_SLOT_SIZE);
        MmUnmapLockedPages(k, spare->mdl);
        old = v->mdl;
        MemMove(v, spare->mdl, TRUE, 0, flush);
        IoFreeMdl(old);
        spare->mdl = NULL;                  // its pages and its place in gTotal are v's now
    }
    gSlotUsed[slot] = FALSE;
    ok = TRUE;
    if (a) {
        for (ULONG i = 0; i < a->size >> 12; i++) MmGetMdlPfnArray(to)[i] = (PFN_NUMBER)((NX_SLOT_BASE + (ULONGLONG)slot * NX_SLOT_SIZE) >> 12) + i;
        to->MdlFlags |= MDL_PAGES_LOCKED | MDL_IO_SPACE;
        was = a->cached;
        from = a->kva ? a->kva : (a->kva = MmMapLockedPagesSpecifyCache(a->mdl, KernelMode, was ? MmCached : MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute));
        k = MmMapLockedPagesSpecifyCache(to, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
        if (from && k) {
            RtlCopyMemory(k, from, a->size);
            old = a->mdl;
            MemMove(a, to, FALSE, slot + 1, flush);
            a->kva = k;
            gSlotUsed[slot] = TRUE;
            to = NULL;
            gTotal -= a->size;
        } else { if (k) MmUnmapLockedPages(k, to); ok = FALSE; old = NULL; }
    } else old = NULL;
    BbSet(10, 4);
    for (ULONG i = 1; i < 256; i++) if (flush[i] && !TlbFlush(i)) Kill(DEAD_HANG);
    if (old && !gReachable) PagesFree(old);
unlock:
    if (spare && !spare->mdl) {             // only the empty shell is left
        MEM **pp;
        for (pp = &gMems; *pp; pp = &(*pp)->next) if (*pp == spare) { *pp = spare->next; break; }
        ExFreePoolWithTag(spare, 'gPxN');
        spare = NULL;
    }
    GpuUnlock();
    BbSet(10, 5); BbSet(18, BbUs());
out:
    if (to) IoFreeMdl(to);
    if (spare) { GpuLock(); MemPut(spare); GpuUnlock(); }
    return ok;
}

static ULONGLONG MemName(MEM *m)            // lock held; the name other programs find it by, not to be guessed
{
    while (!m->name) {
        ULONG seed = (ULONG)KeQueryPerformanceCounter(NULL).QuadPart ^ (ULONG)((ULONG_PTR)m >> 4);
        ULONGLONG n = (ULONGLONG)RtlRandomEx(&seed) << 33 ^ (ULONGLONG)RtlRandomEx(&seed) << 11 ^ RtlRandomEx(&seed);
        MEM *o;
        for (o = gMems; o && o->name != n; o = o->next) ;
        if (!o) m->name = n;
    }
    return m->name;
}

static MEM *MemFind(ULONGLONG name)         // adds a reference; lock not held
{
    MEM *m;
    GpuLock();
    for (m = name ? gMems : NULL; m && m->name != name; m = m->next) ;
    if (m) m->refs++;
    GpuUnlock();
    return m;
}

// The view a program has of its memory. Lock held, in the program's own process.
static PVOID UserMap(MEM *m)
{
    PVOID p;
    __try {
        p = MmMapLockedPagesSpecifyCache(m->mdl, UserMode, m->cached ? MmCached : MmWriteCombined, NULL, FALSE,
                                         NormalPagePriority | MdlMappingNoExecute);
    } __except (EXCEPTION_EXECUTE_HANDLER) { p = NULL; }
    return p;
}

// Without a view (map = FALSE) memory takes none of the program's addresses: 32-bit programs only have 4 GB of them.
static NTSTATUS BufNew(CLIENT *c, MEM *m, ULONGLONG out[2], BOOLEAN map)    // takes over the caller's reference
{
    BOOLEAN cached;
    ULONGLONG attr;
    PPFN_NUMBER pfn;
    ULONG size = m->size, n, at, run = 0, pass;
    BUF *b;
    n = ((size + 0xFFFF) >> 16) + 1;        // one step kept free behind every buffer
    b = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*b), 'gPxN');
    if (!b) goto fail;
    b->size = size; b->c = c; b->mem = m;
    GpuLock();                              // from here on KTake can not give m other pages
    cached = m->cached;
    attr = (1ULL << 6) | (1ULL << 10) | (1ULL << 11) | 3 | (cached ? (1ULL << 2) | (3ULL << 8) : (2ULL << 8));
    pfn = MmGetMdlPfnArray(m->mdl);
    b->user = map ? UserMap(m) : NULL;
    if (map && !b->user) { GpuUnlock(); goto fail; }
    b->proc = PsGetCurrentProcess();
    ObReferenceObject(b->proc);
    for (pass = 0; pass < 3; pass++) {
        if (pass == 2) { Quiet(); Reap(); }
        for (run = 0, at = n > 17 ? 0 : pass ? V_SMALL : max(c->hint, V_SMALL); at < (n > 17 ? V_SMALL : V_STEPS) && run < n; at++) run = c->used[at] ? 0 : run + 1;
        if (run >= n) break;
    }
    if (run < n) for (run = 0, at = 0; at < V_STEPS && run < n; at++) run = c->used[at] ? 0 : run + 1;     // its own part is full: anywhere
    if (run < n) { gVaN++; goto fail_locked; }
    at -= n;
    b->va = V_BASE + ((ULONGLONG)at << 16);
    if (!PtFill(c, b->va, pfn, size >> 12, attr)) goto fail_locked;
    __dsb(_ARM64_BARRIER_SY);
    for (ULONG i = 0; i < n; i++) c->used[at + i] = 1;
    if (n <= 17) c->hint = at + n;
    b->next = c->bufs; c->bufs = b;
    out[0] = b->va; out[1] = (ULONGLONG)b->user;
    GpuUnlock();
    return STATUS_SUCCESS;
fail_locked:
    Detach(b);
    GpuUnlock();
fail:
    if (b) ExFreePoolWithTag(b, 'gPxN');
    GpuLock(); MemPut(m); GpuUnlock();
    return STATUS_INSUFFICIENT_RESOURCES;
}

// Change of tables inside the command stream: no waiting. 0 off, 1 on, 2 switched off after trouble.
static ULONG gRingSw, gRingN, gCpuN, gSwitchUs, gLockUs, gJobs;
static ULONGLONG gRingAt2;
static ULONGLONG NowUs(void)
{
    LARGE_INTEGER f, t = KeQueryPerformanceCounter(&f);
    return (ULONGLONG)t.QuadPart * 1000000 / (ULONGLONG)f.QuadPart;
}
static void RingSwTrouble(void)             // a fault or hang within a second of such a change: back to the slow way
{
    static ULONG n;
    if (gRingSw == 1 && NowMs() - gRingAt2 < 3000) { gRingSw = ++n < 4 ? 2 : 3; gRingAt2 = NowMs(); SetDw(L"RingTrouble", gRingN); }
}
static void RingSwOpen(void)                // at every power up: the secure world lets the GPU write its table register
{
    ULONGLONG ans = 0;
    LONG rc;
    if (gRingSw == 3 || (gRingSw == 2 && NowMs() - gRingAt2 < 60000)) return;        // some time off after trouble, for good after the fourth
    gRingSw = 0;
    if (!GetDw(L"RingSwitch", 1)) return;
    gScm4 = 0xFFFFFFFF;
    rc = Scm3(0x42000C1BULL, 4, 0xFFFF0000, 0xFFFFFFFF, 0xFFFFFFFF, &ans);
    gScm4 = 0;
    SetDw(L"Aperture", (ULONG)rc);
    if (!rc) gRingSw = 1;
}
static void RingSwitch(CLIENT *c)           // lock held, room in the ring checked
{
    ULONGLONG t = c->rootpa | (ULONGLONG)c->asid << 48;
    RingCmd(0x17, 1); Ring(B(31) | 3);      // both pipes meet
    RingCmd(0x1F, 1); Ring(0xF);            // nothing carried over from the other program
    RingCmd(0x17, 1); Ring(3);
    RingCmd(0x46, 1); Ring(0x26);           // depth helper cache
    RingCmd(0x17, 1); Ring(B(31) | 1);      // only BR changes tables
    RingCmd(0x53, 3); Ring((ULONG)t); Ring((ULONG)(t >> 32)); Ring(c->asid);
    RingCmd(0x17, 1); Ring(B(31) | 1);
    gCur = c; gRingN++; gRingAt2 = NowMs();
}

// The GPU takes another client's tables. Only while it rests, so nothing can run with the wrong ones.
static BOOLEAN Switch(CLIENT *c)
{
    ULONGLONG t;
    ULONG i;
    if (gCur == c || gDown) return !gDown;
    Quiet();
    if (gDown) return FALSE;
    for (i = 0; i < 20000 && (Cr(0x00012) & ~1u) && !gCoreLost; i++) KeStallExecutionProcessor(5);
    if (i == 20000 || gCoreLost) { Kill(DEAD_HANG); return FALSE; }
    t = c ? c->rootpa | (ULONGLONG)c->asid << 48 : gCorePa;
    Wr(S_CB(0, CB_TTBR0), (ULONG)t);
    Wr(S_CB(0, CB_TTBR0 + 4), (ULONG)(t >> 32));
    if (!TlbFlush(c ? c->asid : 0)) { Kill(DEAD_HANG); return FALSE; }
    gCur = c;
    return TRUE;
}

#include "sparse.inc"

static CLIENT *ClientNew(void)
{
    CLIENT *c = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*c), 'gPxN');
    ULONGLONG pa;
    ULONG a;
    if (!c) return NULL;
    c->l3 = ExAllocatePool2(POOL_FLAG_NON_PAGED, V_GB * 512 * sizeof(*c->l3), 'gPxN');
    c->used = ExAllocatePool2(POOL_FLAG_NON_PAGED, V_STEPS, 'gPxN');
    c->root = TablePage(&c->rootpa);
    if (!c->l3 || !c->used || !c->root) goto fail;
    for (ULONG i = 0; i < V_GB; i++) {
        if (!(c->l2[i] = TablePage(&pa))) goto fail;
        c->root[(V_BASE >> 30) + i] = pa | 3;
    }
    GpuLock();
    for (a = 1; a < 256 && gAsids[a]; a++) ;
    if (a < 256) {
        gAsids[a] = 1;
        c->asid = a; c->gen = gGen;
        if (!gDown) c->root[0] = (gCorePa + 0x1000) | 3;
        c->next = gClients; gClients = c;
    }
    GpuUnlock();
    if (a < 256) return c;
fail:
    for (ULONG i = 0; i < V_GB; i++) if (c->l2[i]) MmFreeContiguousMemory(c->l2[i]);
    if (c->root) MmFreeContiguousMemory(c->root);
    if (c->l3) ExFreePoolWithTag(c->l3, 'gPxN');
    if (c->used) ExFreePoolWithTag(c->used, 'gPxN');
    ExFreePoolWithTag(c, 'gPxN');
    return NULL;
}

static void ClientEnd(CLIENT *c)            // lock held; the struct itself goes at close
{
    CLIENT **pp;
    while (c->ranges) { RANGE *r = c->ranges; c->ranges = r->next; SpRelease(r); }
    while (c->bufs) { BUF *b = c->bufs; c->bufs = b->next; BufFree(b); }
    Quiet();
    c->ending = TRUE;                       // finished, or the GPU is off: its jobs do not run again
    for (ULONG i = 0; i < 256; i++) if (gJob[i].c == c) gJob[i].c = NULL;
    Reap();
    if (gCur == c) Switch(NULL);
    if (!gDown && !TlbFlush(c->asid)) Kill(DEAD_HANG);
    for (pp = &gClients; *pp; pp = &(*pp)->next) if (*pp == c) { *pp = c->next; break; }
    if (gReachable) return;                 // the GPU may still walk these tables: never reuse them
    for (ULONG i = 0; i < V_GB * 512; i++) if (c->l3[i]) MmFreeContiguousMemory(c->l3[i]);
    for (ULONG i = 0; i < V_GB; i++) MmFreeContiguousMemory(c->l2[i]);
    for (ULONG i = 0; i < 64; i++) if (c->sl2[i]) MmFreeContiguousMemory(c->sl2[i]);
    if (c->chunk) ExFreePoolWithTag(c->chunk, 'gPxN');
    if (c->sused) ExFreePoolWithTag(c->sused, 'gPxN');
    MmFreeContiguousMemory(c->root);
    ExFreePoolWithTag(c->l3, 'gPxN');
    ExFreePoolWithTag(c->used, 'gPxN');
    gAsids[c->asid] = 0;
}

// Every 2 s, no lock: a hot battery (nxtemp's reading; it stops charging from about 45 C) limits the speed
static void Batt(void)
{
    // An emergency stop only: nothing in the firmware looks after a hot battery while it is used. RedMagic's own software starts at 46 C (46/48/50/52);
    // until 7.39 so did this. The steps are those of the "ultra" mode of our Android app.
    static const ULONG kAt[4] = { 600, 620, 640, 650 }, kTo[4] = { 832, 607, 525, 389 };
    static ULONG k, lvl;
    ULONG b = 0, c;
    RTL_QUERY_REGISTRY_TABLE q[2] = { 0 };
    if (k++ % 100) return;
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = L"BattC10"; q[0].EntryContext = &b;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_NONE;
    if (!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxtemp", q, NULL, NULL)) || b > 1000) b = 0;
    while (lvl < 4 && b >= kAt[lvl]) lvl++;
    while (lvl && b < kAt[lvl - 1] - 20) lvl--;
    c = ARRAYSIZE(kMHz) - 1;
    if (lvl) while (c > 1 && kMHz[c] > kTo[lvl - 1]) c--;
    if (b >= 670) c = 1;
    gBattCap = c;
}

static void Stats(void)                     // once a second while there is work, for the people who tune this
{
    static ULONG k, was;
    ULONG v[23] = { gJobs, gRingN, gCpuN, gSwitchUs, gLockUs, gDown ? 0 : kMHz[gSpeed], gLoad, gTempNow, gBigN, gPageN, gSlowN, gHits, gLate, gNewUs, gNewMost, gParkN, gParkMost, gParkOk, (ULONG)(gTotal >> 20), gShortN, gVaN, gFullN, gFreeMb };
    if (++k % 50 || gJobs == was) return;
    was = gJobs;
    Set(L"Stats", REG_BINARY, v, sizeof(v));
}

// lock held, GPU on: puts a job into the ring under the number f
static NTSTATUS SubmitRaw(CLIENT *c, const IB *ib, ULONG n, ULONG f)
{
    ULONG i;
    if (gCur != c && !(gRingSw == 1 && gCur)) {
        ULONGLONG t0 = NowUs();
        if (!Switch(c)) return STATUS_DEVICE_NOT_READY;
        gCpuN++; gSwitchUs += (ULONG)(NowUs() - t0);
    }
    for (i = 0; i < 20000; i++) {           // room in the ring
        ULONG rp = Cr(C_RPTR);
        if (gCoreLost) return STATUS_DEVICE_NOT_READY;
        if (((rp + 0x2000 - gRingAt - 1) & 0x1FFF) >= 128 + 4 * n && f - Done() < 200) break;
        KeStallExecutionProcessor(50);
    }
    if (i == 20000) return STATUS_DEVICE_BUSY;
    if (gCur != c) RingSwitch(c);
    RingCmd(0x17, 1); Ring(3);              // both pipes
    RingCmd(0x46, 1); Ring(0x33);           // forget what the shader cache holds: addresses may have new owners
    RingCmd(0x65, 1); Ring(0x101);          // marker: no power saving in between
    for (i = 0; i < n; i++) { RingCmd(0x3F, 3); Ring((ULONG)ib[i].va); Ring((ULONG)(ib[i].va >> 32)); Ring(ib[i].words); }
    RingCmd(0x17, 1); Ring(1);              // BR
    RingCmd(0x46, 1); Ring(0x18);           // depth, colour caches
    RingCmd(0x46, 1); Ring(0x19);
    RingCmd(0x17, 1); Ring(2);              // BV reports first
    RingCmd(0x46, 4); Ring(0x31 | B(27)); Ring(FENCE_VA_BV); Ring(0); Ring(f);
    RingCmd(0x17, 1); Ring(1);
    RingCmd(0x14, 4); Ring(0); Ring(FENCE_VA_BV); Ring(0); Ring(f);
    RingCmd(0x46, 4); Ring(0x31 | B(27)); Ring(FENCE_VA); Ring(0); Ring(f);
    RingCmd(0x17, 1); Ring(3);
    RingCmd(0x65, 1); Ring(0x100);
    __dsb(_ARM64_BARRIER_SY);
    gFence = gReal = f;
    gLastJob = NowMs();
    if (gBb) { volatile ULONG *e = gBb + 0x900 + 4 * (f & 127); e[0] = f; e[1] = c->asid << 16 | n; e[2] = BbUs(); e[3] = gRingAt; }     // +0x2400
    BbSet(7, f);
    Cw(C_WPTR, gRingAt);
    return STATUS_SUCCESS;
}

static NTSTATUS Submit(CLIENT *c, const IB *ib, ULONG n, ULONG *fence)      // n command buffers as one job
{
    BUF *b, *l = NULL;
    ULONG f, i, tries;
    NTSTATUS st;
    if (!n || n > IB_MAX) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < n; i++) {
        ULONGLONG va = ib[i].va;
        ULONG words = ib[i].words;
        if ((va & 3) || !words || words > 0xFFFFF) return STATUS_INVALID_PARAMETER;
        if (l && va >= l->va && va - l->va < l->size && (ULONGLONG)words * 4 <= l->size - (va - l->va)) continue;     // mostly the same buffer as before
        for (b = c->bufs; b; b = b->next)
            if (va >= b->va && va - b->va < b->size && (ULONGLONG)words * 4 <= b->size - (va - b->va)) break;
        if (!b) return STATUS_ACCESS_DENIED;
        l = b;
    }
    for (tries = 0; ; tries++) {            // again if somebody else's job stopped the GPU in the meantime
        if (c->gen != gGen || gStopped || tries == 5) return STATUS_DEVICE_NOT_READY;
        if (!PowerUp()) { if (NowMs() < gRest) return STATUS_DEVICE_NOT_READY; continue; }
        f = gFence + 1;
        st = SubmitRaw(c, ib, n, f);
        if (NT_SUCCESS(st)) break;
        if (!gDown) return st;
    }
    gJobs++;
    gTop = f;
    if (gIbAt + n > ARRAYSIZE(gIbs)) gIbAt = 0;
    RtlCopyMemory(gIbs + gIbAt, ib, n * sizeof(*ib));
    gJob[f & 255].c = c; gJob[f & 255].n = n; gJob[f & 255].at = gIbAt;
    gIbAt += n;
    *fence = f;
    return STATUS_SUCCESS;
}

static NTSTATUS Finish(PIRP irp, NTSTATUS st, ULONG_PTR n)
{
    irp->IoStatus.Status = st;
    irp->IoStatus.Information = n;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return st;
}

// ---- for the display driver ----
static MEM *NTAPI KNew(ULONGLONG size)
{
    MEM *m = MemNew(size, TRUE);
    if (m) { GpuLock(); MemName(m); GpuUnlock(); }
    return m;
}
static MEM *NTAPI KGet(ULONGLONG name) { return MemFind(name); }
static void NTAPI KPut(MEM *m) { GpuLock(); MemPut(m); GpuUnlock(); }
static PVOID NTAPI KMap(MEM *m)
{
    GpuLock();
    if (!m->kva) m->kva = MmMapLockedPagesSpecifyCache(m->mdl, KernelMode, m->cached ? MmCached : MmWriteCombined, NULL, FALSE,
                                                       NormalPagePriority | MdlMappingNoExecute);
    GpuUnlock();
    return m->kva;
}
static void NTAPI KPerf(NXK_PERF *p) { p->mhz = gDown ? 0 : kMHz[gSpeed]; p->mhz_max = kMHz[gMaxSpeed]; p->load = gDown ? 0 : gLoad; p->temp = gTempNow; }
static const NXK_API kApi = { NXK_VERSION, KNew, KGet, KPut, KMap, KTake, KPerf };

static NTSTATUS Dispatch(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    CLIENT *c = sp->FileObject ? sp->FileObject->FsContext : NULL;
    ULONG *w = irp->AssociatedIrp.SystemBuffer, in, out;
    NTSTATUS st = STATUS_SUCCESS;
    ULONG n = 0;
    UNREFERENCED_PARAMETER(dev);

    switch (sp->MajorFunction) {
    case IRP_MJ_CREATE:
        c = ClientNew();
        if (!c) return Finish(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
        sp->FileObject->FsContext = c;
        return Finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLEANUP:
        GpuLock();
        if (c) ClientEnd(c);
        GpuUnlock();
        return Finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLOSE:
        if (c) ExFreePoolWithTag(c, 'gPxN');
        return Finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_SHUTDOWN:
    {
        ULONGLONG t0 = NowMs();
        GpuLock();
        gStopped = TRUE;
        Kill(DEAD_STOPPED);
        GpuUnlock();
        SetDw(L"DownMs", (ULONG)(NowMs() - t0));
        ZwFlushKey(gKey);
        return Finish(irp, STATUS_SUCCESS, 0);
    }
    case IRP_MJ_INTERNAL_DEVICE_CONTROL:    // from the display driver only (programs cannot send these)
        if (sp->Parameters.DeviceIoControl.IoControlCode != NXK_GET || irp->RequestorMode != KernelMode
            || sp->Parameters.DeviceIoControl.OutputBufferLength < FIELD_OFFSET(NXK_API, Take)) return Finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
        n = min(sp->Parameters.DeviceIoControl.OutputBufferLength, sizeof(kApi));
        RtlCopyMemory(irp->UserBuffer, &kApi, n);
        return Finish(irp, STATUS_SUCCESS, n);
    case IRP_MJ_DEVICE_CONTROL:
        break;
    default:
        return Finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }

    in = sp->Parameters.DeviceIoControl.InputBufferLength;
    out = sp->Parameters.DeviceIoControl.OutputBufferLength;
    switch (sp->Parameters.DeviceIoControl.IoControlCode) {
    case IO_INFO:                           // out: version, chip, dead, fence, done, temperature, fault status, address low, high
        if (out < 36) { st = STATUS_BUFFER_TOO_SMALL; break; }
        GpuLock();
        w[0] = NXGPU_VER; w[1] = 0x44050001; w[2] = c->gen != gGen || (!gOnDemand || gStopped || NowMs() < gRest ? gDown : 0) ? gDead : 0; w[3] = gFence; w[4] = Done();
        w[5] = gDown ? 0 : (ULONG)GpuTemp(1);
        w[6] = gFaultAddr[0]; w[7] = gFaultAddr[1]; w[8] = gFaultAddr[2];
        n = 36;
        if (out >= 44) { w[9] = gDown ? 0 : kMHz[gSpeed]; w[10] = gDown ? 0 : gLoad; n = 44; }     // speed in MHz, load in %
        if (out >= 52) {                    // how far the GPU's clock (the one it stamps with) is ahead of the CPU's counter, 64 bits
            static LONGLONG ahead;
            if (!gDown) {
                ULONG hi, lo, h2 = Rd(GMU_AO_LO + 4);
                ULONGLONG t;
                do { hi = h2; t = (ULONGLONG)_ReadStatusReg(ARM64_CNTVCT); lo = Rd(GMU_AO_LO); h2 = Rd(GMU_AO_LO + 4); } while (hi != h2);
                ahead = (LONGLONG)(((ULONGLONG)hi << 32 | lo) - t);
            }
            RtlCopyMemory(w + 11, &ahead, 8); n = 52;
        }
        GpuUnlock();
        break;
    case IO_ALLOC: {                        // in: size, 1 = cached | 2 = no view yet, see IO_MAP (may be left out). out: GPU address, our address (64 bits each)
        ULONGLONG r[2] = { 0, 0 };
        if (in < 4 || out < 16) { st = STATUS_BUFFER_TOO_SMALL; break; }
        // also for who lost the GPU: Mesa writes on through a buffer it did not get, and crashes; its next job is refused anyway
        st = gDown && !gOnDemand ? STATUS_DEVICE_NOT_READY : STATUS_SUCCESS;
        if (NT_SUCCESS(st)) {
            MEM *m = MemNew(w[0], in >= 8 && (w[1] & 1));
            st = m ? BufNew(c, m, r, !(in >= 8 && (w[1] & 2))) : STATUS_INSUFFICIENT_RESOURCES;
        }
        if (NT_SUCCESS(st)) { RtlCopyMemory(w, r, 16); n = 16; }
        break;
    }
    case IO_FREE: {                         // in: GPU address (64 bits)
        BUF **pp, *b = NULL;
        ULONGLONG va;
        if (in < 8) { st = STATUS_BUFFER_TOO_SMALL; break; }
        RtlCopyMemory(&va, w, 8);
        GpuLock();
        for (pp = &c->bufs; *pp; pp = &(*pp)->next) if ((*pp)->va == va) { b = *pp; *pp = b->next; break; }
        if (b) BufFree(b); else st = STATUS_NOT_FOUND;
        GpuUnlock();
        break;
    }
    case IO_MAP: {                          // in: GPU address (64 bits), 1 = view on, 0 = off. out: our address (64 bits)
        ULONGLONG va, at;
        BUF *b;
        if (in < 12 || out < 8) { st = STATUS_BUFFER_TOO_SMALL; break; }
        RtlCopyMemory(&va, w, 8);
        GpuLock();
        for (b = c->bufs; b && b->va != va; b = b->next) ;
        if (!b) st = STATUS_NOT_FOUND;
        else if (b->proc != PsGetCurrentProcess()) st = STATUS_INVALID_DEVICE_REQUEST;
        else if ((w[2] & 1) && !b->user) { b->user = UserMap(b->mem); if (!b->user) st = STATUS_NO_MEMORY; }
        else if (!(w[2] & 1) && b->user) { MmUnmapLockedPages(b->user, b->mem->mdl); b->user = NULL; }
        at = b ? (ULONGLONG)b->user : 0;
        GpuUnlock();
        if (NT_SUCCESS(st)) { RtlCopyMemory(w, &at, 8); n = 8; }
        break;
    }
    case IO_EXPORT: {                       // in: GPU address (64 bits). out: name (64 bits)
        ULONGLONG va, name = 0;
        BUF *b;
        if (in < 8 || out < 8) { st = STATUS_BUFFER_TOO_SMALL; break; }
        RtlCopyMemory(&va, w, 8);
        GpuLock();
        for (b = c->bufs; b && b->va != va; b = b->next) ;
        if (b) name = MemName(b->mem);
        GpuUnlock();
        if (!b) { st = STATUS_NOT_FOUND; break; }
        RtlCopyMemory(w, &name, 8); n = 8;
        break;
    }
    case IO_IMPORT: {                       // in: name (64 bits). out: GPU address, our address (64 bits each), size, cached
        ULONGLONG name, r[2] = { 0, 0 };
        ULONG size, cached;
        MEM *m;
        if (in < 8 || out < 24) { st = STATUS_BUFFER_TOO_SMALL; break; }
        if (gDown && !gOnDemand) { st = STATUS_DEVICE_NOT_READY; break; }
        RtlCopyMemory(&name, w, 8);
        m = name == NX_SLOT_NAME ? MemSlot() : MemFind(name);
        if (!m) { st = STATUS_NOT_FOUND; break; }
        size = m->size; cached = m->cached;
        st = BufNew(c, m, r, TRUE);
        if (NT_SUCCESS(st)) { RtlCopyMemory(w, r, 16); w[4] = size; w[5] = cached; n = 24; }
        break;
    }
    case IO_SPRESERVE: {                    // in: size (64 bits), 1 = empty parts read as zero. out: GPU address (64 bits)
        ULONGLONG size, va = 0;
        if (in < 12 || out < 8) { st = STATUS_BUFFER_TOO_SMALL; break; }
        RtlCopyMemory(&size, w, 8);
        GpuLock();
        st = SpReserve(c, size, w[2] & 1, &va);
        GpuUnlock();
        if (NT_SUCCESS(st)) { RtlCopyMemory(w, &va, 8); n = 8; }
        break;
    }
    case IO_SPRELEASE: {                    // in: GPU address (64 bits)
        RANGE **pp, *r = NULL;
        ULONGLONG va;
        if (in < 8) { st = STATUS_BUFFER_TOO_SMALL; break; }
        RtlCopyMemory(&va, w, 8);
        GpuLock();
        for (pp = &c->ranges; *pp; pp = &(*pp)->next) if ((*pp)->va == va) { r = *pp; *pp = r->next; break; }
        if (r) SpRelease(r); else st = STATUS_NOT_FOUND;
        GpuUnlock();
        break;
    }
    case IO_SPBIND:                         // in: any number of { GPU address, size, buffer's GPU address or 0, place in the buffer } (64 bits each)
        if (!in || in % sizeof(SPBIND) || in > 65536) { st = STATUS_INVALID_PARAMETER; break; }
        GpuLock();
        st = SpBind(c, (SPBIND *)w, in / sizeof(SPBIND));
        GpuUnlock();
        break;
    case IO_JOIN:                           // a program that lost the device starts again with a new one
        GpuLock();
        if (gStopped || NowMs() < gRest) st = STATUS_DEVICE_NOT_READY; else c->gen = gGen;
        GpuUnlock();
        break;
    case IO_SUBMIT: {                       // in: GPU address (64 bits), words. out: job number
        IB ib;
        ULONG f = 0;
        if (in < 12 || out < 4) { st = STATUS_BUFFER_TOO_SMALL; break; }
        RtlCopyMemory(&ib.va, w, 8); ib.words = w[2];
        GpuLock();
        st = Submit(c, &ib, 1, &f);
        GpuUnlock();
        if (NT_SUCCESS(st)) { w[0] = f; n = 4; }
        break;
    }
    case IO_SUBMITN: {                      // in: up to IB_MAX of { GPU address (64 bits), words, 0 }. out: job number
        ULONG f = 0;
        if (!in || in % sizeof(IB) || in > IB_MAX * sizeof(IB) || out < 4) { st = STATUS_INVALID_PARAMETER; break; }
        { ULONGLONG t0 = NowUs(); GpuLock(); gLockUs += (ULONG)(NowUs() - t0); }
        st = Submit(c, (IB *)w, in / sizeof(IB), &f);
        GpuUnlock();
        if (NT_SUCCESS(st)) { w[0] = f; n = 4; }
        break;
    }
    case IO_WAIT: {                         // in: job number, milliseconds
        ULONG f, ms, k = 0;
        ULONGLONG t0 = NowMs();
        LARGE_INTEGER t;
        PEX_TIMER tm = NULL;
        if (in < 8) { st = STATUS_BUFFER_TOO_SMALL; break; }
        f = w[0]; ms = w[1] > 60000 ? 60000 : w[1];
        t.QuadPart = -10000;
        for (;;) {
            BOOLEAN dn, dead;
            GpuLock();
            dn = (LONG)(Done() - f) >= 0; if (dn) Faulted(); dead = c->gen != gGen;
            if (!dead && (LONG)(gFence - f) < 0) st = STATUS_INVALID_PARAMETER;
            GpuUnlock();
            if (dead) { st = STATUS_DEVICE_NOT_READY; break; }
            if (dn || st) break;
            if (!ms || NowMs() - t0 > ms) { st = STATUS_IO_TIMEOUT; break; }
            if (k++ < 5) { KeStallExecutionProcessor(20); continue; }
            if (!tm) tm = ExAllocateTimer(NULL, NULL, EX_TIMER_HIGH_RESOLUTION);        // finer steps than Windows' clock
            if (!tm) { KeDelayExecutionThread(KernelMode, FALSE, &t); continue; }
            ExSetTimer(tm, -2500, 0, NULL);
            KeWaitForSingleObject(tm, Executive, KernelMode, FALSE, NULL);
        }
        if (tm) ExDeleteTimer(tm, TRUE, FALSE, NULL);
        break;
    }
    default:
        st = STATUS_INVALID_DEVICE_REQUEST;
    }
    return Finish(irp, st, n);
}

// The system, administrators and signed-in users may open the device. Store-style apps (Start menu, Settings) run in app
// containers at low integrity and draw with the GPU too: they are named on their own and by a low label.
static BOOLEAN WhoMayOpen(PDEVICE_OBJECT dev)
{
    SECURITY_DESCRIPTOR sd;
    ULONG64 buf[32];
    PACL acl = (PACL)buf;
    struct { ACL a; SYSTEM_MANDATORY_LABEL_ACE e; ULONG more[4]; } low;
    ULONG sl = RtlLengthSid(SeExports->SeLowMandatorySid);
    HANDLE h;
    NTSTATUS st;
    if (!NT_SUCCESS(RtlCreateAcl(acl, sizeof(buf), ACL_REVISION))) return FALSE;
    if (!NT_SUCCESS(RtlAddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, SeExports->SeLocalSystemSid))) return FALSE;
    if (!NT_SUCCESS(RtlAddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, SeExports->SeAliasAdminsSid))) return FALSE;
    if (gOnDemand && !NT_SUCCESS(RtlAddAccessAllowedAce(acl, ACL_REVISION, FILE_GENERIC_READ | FILE_GENERIC_WRITE, SeExports->SeAuthenticatedUsersSid))) return FALSE;
    if (gOnDemand && !NT_SUCCESS(RtlAddAccessAllowedAce(acl, ACL_REVISION, FILE_GENERIC_READ | FILE_GENERIC_WRITE, SeExports->SeAllAppPackagesSid))) return FALSE;
    if (!NT_SUCCESS(RtlCreateSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION))) return FALSE;
    if (!NT_SUCCESS(RtlSetDaclSecurityDescriptor(&sd, TRUE, acl, FALSE))) return FALSE;
    if (!NT_SUCCESS(ObOpenObjectByPointer(dev, OBJ_KERNEL_HANDLE, NULL, WRITE_DAC | WRITE_OWNER, NULL, KernelMode, &h))) return FALSE;
    st = ZwSetSecurityObject(h, DACL_SECURITY_INFORMATION, &sd);
    if (NT_SUCCESS(st) && gOnDemand) {
        NTSTATUS s2;
        RtlZeroMemory(&low, sizeof(low));
        low.a.AclRevision = ACL_REVISION; low.a.AclSize = sizeof(low); low.a.AceCount = 1;
        low.e.Header.AceType = SYSTEM_MANDATORY_LABEL_ACE_TYPE;
        low.e.Header.AceSize = (USHORT)(FIELD_OFFSET(SYSTEM_MANDATORY_LABEL_ACE, SidStart) + sl);
        low.e.Mask = SYSTEM_MANDATORY_LABEL_NO_WRITE_UP;
        RtlCopyMemory(&low.e.SidStart, SeExports->SeLowMandatorySid, sl);
        RtlCreateSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
        sd.Sacl = &low.a; sd.Control |= SE_SACL_PRESENT;
        s2 = ZwSetSecurityObject(h, LABEL_SECURITY_INFORMATION, &sd);
        if (!NT_SUCCESS(s2)) DbgPrint("nxgpu: no low label: %08x\n", s2);        // sandboxed programs then draw without the GPU
    }
    ZwClose(h);
    return NT_SUCCESS(st);
}

static BOOLEAN DeviceUp(PDRIVER_OBJECT D)
{
    UNICODE_STRING n, l;
    HANDLE h;
    RtlInitUnicodeString(&n, L"\\Device\\nxgpu");
    RtlInitUnicodeString(&l, L"\\DosDevices\\nxgpu");
    if (!NT_SUCCESS(IoCreateDevice(D, 0, &n, 0x8A30, FILE_DEVICE_SECURE_OPEN, FALSE, &gDev))) return FALSE;
    if (!WhoMayOpen(gDev)) goto fail;       // nobody can open it before DriverEntry returns
    if (!NT_SUCCESS(IoCreateSymbolicLink(&l, &n))) goto fail;
    if (!NT_SUCCESS(IoRegisterShutdownNotification(gDev))) { IoDeleteSymbolicLink(&l); goto fail; }
    D->MajorFunction[IRP_MJ_CREATE] = D->MajorFunction[IRP_MJ_CLEANUP] = D->MajorFunction[IRP_MJ_CLOSE] =
        D->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = D->MajorFunction[IRP_MJ_DEVICE_CONTROL] = D->MajorFunction[IRP_MJ_SHUTDOWN] = Dispatch;
    KeInitializeEvent(&gStopEvt, NotificationEvent, FALSE);
    KeInitializeEvent(&gStockEvt, SynchronizationEvent, FALSE);
    ExInitializeFastMutex(&gStockLock);
    if (!NT_SUCCESS(PsCreateSystemThread(&h, SYNCHRONIZE, NULL, NULL, NULL, Watch, NULL))) {
        IoUnregisterShutdownNotification(gDev);
        IoDeleteSymbolicLink(&l);
        goto fail;
    }
    ObReferenceObjectByHandle(h, SYNCHRONIZE, *PsThreadType, KernelMode, &gThread, NULL);
    ZwClose(h);
    if (NT_SUCCESS(PsCreateSystemThread(&h, SYNCHRONIZE, NULL, NULL, NULL, Stock, NULL))) {
        ObReferenceObjectByHandle(h, SYNCHRONIZE, *PsThreadType, KernelMode, &gStockThread, NULL);
        ZwClose(h);
    }
    return TRUE;
fail:
    IoDeleteDevice(gDev);
    gDev = NULL;
    return FALSE;
}

static void DeviceDown(void)
{
    UNICODE_STRING l;
    if (!gDev) return;
    KeSetEvent(&gStopEvt, 0, FALSE);
    KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(gThread);
    if (gStockThread) { KeWaitForSingleObject(gStockThread, Executive, KernelMode, FALSE, NULL); ObDereferenceObject(gStockThread); gStockThread = NULL; }
    RtlInitUnicodeString(&l, L"\\DosDevices\\nxgpu");
    IoUnregisterShutdownNotification(gDev);
    IoDeleteSymbolicLink(&l);
    IoDeleteDevice(gDev);
    gDev = NULL;
}

