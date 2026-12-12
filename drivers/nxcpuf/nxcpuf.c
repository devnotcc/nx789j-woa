// NX789J CPU DVFS for Windows via SCMI perf (protocol 0x13) to the CPUCP, same channel Linux uses:
//   shmem  0x17B4E000 (tx channel, 0x200)      doorbell  0x17830000 + 0x100 + chan*8 + 4 (qcom cpucp-v2 mbox, chan 0)
//   domain 0 = CPUs 0-5, domain 1 = CPUs 6-7 (WyUEFI np05j DT: power-domains <&scmi_dvfs N>)
// Polling transport only (no mailbox IRQ). Service key values:
//   Mode 0 = query only (default), 1 = static level (Level0/Level1 = perf level value), 2 = load governor
//   Gov: GovPeriodMs (50), GovUpPct (80), GovMarginPct (125)
// Out: Proto*, Dom*Name, Dom*Levels (REG_BINARY u32 triples), Dom*Cur, Dom*Lim*, Gov*.
#include <ntddk.h>

#define SHMEM_PA    0x17B4E000ULL
#define MBOX_TX_PA  0x17830000ULL
#define DB_OFF      (0x100 + 0 * 8 + 4)

#define SH_STATUS   0x04
#define SH_FLAGS    0x10
#define SH_LEN      0x14
#define SH_HDR      0x18
#define SH_PAY      0x1C
#define ST_FREE     1u
#define ST_ERR      2u

#define PERF        0x13
#define MAXLV       64

static volatile UCHAR *gSh, *gDb;
static KEVENT gStop;
static PVOID gThread;
static UNICODE_STRING gKey;
static WCHAR gKeyBuf[256];
static ULONG gToken;
static FAST_MUTEX gLock;

#define RD(p, off)     (*(volatile ULONG *)((p) + (off)))
#define WR(p, off, v)  (*(volatile ULONG *)((p) + (off)) = (v))

typedef struct { ULONG Level, Power, Attr; } LV;
typedef struct { ULONG N; LV L[MAXLV]; ULONG Cur, Orig, LimMax, LimMin; WCHAR Name[17]; } DOM;
static DOM gDom[2];
static ULONG gNDom;

static void RegSet(HANDLE h, PCWSTR n, ULONG v)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, n);
    ZwSetValueKey(h, &s, 0, REG_DWORD, &v, sizeof(v));
}
static void RegBin(HANDLE h, PCWSTR n, const void *p, ULONG len)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, n);
    ZwSetValueKey(h, &s, 0, REG_BINARY, (PVOID)p, len);
}
static void RegStr(HANDLE h, PCWSTR n, PCWSTR v)
{
    UNICODE_STRING s;
    ULONG len = 0;
    while (v[len]) len++;
    RtlInitUnicodeString(&s, n);
    ZwSetValueKey(h, &s, 0, REG_SZ, (PVOID)v, (len + 1) * sizeof(WCHAR));
}
static BOOLEAN RegGet(HANDLE h, PCWSTR n, ULONG *v)
{
    UNICODE_STRING s;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len;
    RtlInitUnicodeString(&s, n);
    if (!NT_SUCCESS(ZwQueryValueKey(h, &s, KeyValuePartialInformation, k, sizeof(buf), &len)) || k->Type != REG_DWORD)
        return FALSE;
    *v = *(ULONG *)k->Data;
    return TRUE;
}
static ULONG RegGetD(HANDLE h, PCWSTR n, ULONG def) { ULONG v; return RegGet(h, n, &v) ? v : def; }

static ULONG gErr, gLastStatus, gTimeouts, gMsgs;

// one SCMI exchange; returns payload word count in *OutN (status word excluded). STATUS_* on transport failure.
static NTSTATUS Scmi(ULONG Msg, const ULONG *In, ULONG InN, ULONG *Out, ULONG OutMax, ULONG *OutN)
{
    ULONG i, hdr, len, n;
    LARGE_INTEGER f, t0, t;
    NTSTATUS st = STATUS_SUCCESS;
    ExAcquireFastMutex(&gLock);
    // channel must be free (owned by agent)
    t0 = KeQueryPerformanceCounter(&f);
    while (!(RD(gSh, SH_STATUS) & ST_FREE)) {
        t = KeQueryPerformanceCounter(NULL);
        if ((t.QuadPart - t0.QuadPart) > f.QuadPart / 50) { gTimeouts++; st = STATUS_DEVICE_BUSY; goto out; }
        KeStallExecutionProcessor(5);
    }
    gToken = (gToken + 1) & 0x3FF;
    hdr = (Msg & 0xFF) | (PERF << 10) | (gToken << 18);
    WR(gSh, SH_FLAGS, 0);                    // polling completion
    WR(gSh, SH_LEN, 4 + 4 * InN);
    WR(gSh, SH_HDR, hdr);
    for (i = 0; i < InN; i++) WR(gSh, SH_PAY + 4 * i, In[i]);
    KeMemoryBarrier();
    WR(gSh, SH_STATUS, 0);                   // hand to platform
    KeMemoryBarrier();
    WR(gDb, DB_OFF, 1);                      // doorbell
    gMsgs++;
    t0 = KeQueryPerformanceCounter(NULL);
    while (!(RD(gSh, SH_STATUS) & ST_FREE)) {
        t = KeQueryPerformanceCounter(NULL);
        if ((t.QuadPart - t0.QuadPart) > f.QuadPart / 50) { gTimeouts++; st = STATUS_IO_TIMEOUT; goto out; }
        KeStallExecutionProcessor(5);
    }
    KeMemoryBarrier();
    if (RD(gSh, SH_STATUS) & ST_ERR) { gErr++; st = STATUS_IO_DEVICE_ERROR; goto out; }
    len = RD(gSh, SH_LEN);                   // header + status + payload
    gLastStatus = RD(gSh, SH_PAY);
    if ((LONG)gLastStatus != 0) { st = STATUS_UNSUCCESSFUL; goto out; }
    n = (len >= 8) ? (len - 8) / 4 : 0;
    if (n > OutMax) n = OutMax;
    for (i = 0; i < n; i++) Out[i] = RD(gSh, SH_PAY + 4 + 4 * i);
    if (OutN) *OutN = n;
out:
    ExReleaseFastMutex(&gLock);
    return st;
}

static void Query(HANDLE h)
{
    ULONG o[48], n = 0, d, a[2];
    if (NT_SUCCESS(Scmi(0, NULL, 0, o, 48, &n)) && n) RegSet(h, L"ProtoVersion", o[0]);
    else { RegSet(h, L"ProtoVersionStatus", gLastStatus); return; }
    if (NT_SUCCESS(Scmi(1, NULL, 0, o, 48, &n)) && n) {
        RegSet(h, L"ProtoAttr", o[0]);
        gNDom = o[0] & 0xFFFF;
        if (gNDom > 2) gNDom = 2;
    }
    for (d = 0; d < gNDom; d++) {
        DOM *D = &gDom[d];
        ULONG idx = 0, k;
        WCHAR nm[24];
        static const PCWSTR kAttr[2] = { L"Dom0Attr", L"Dom1Attr" }, kName[2] = { L"Dom0Name", L"Dom1Name" },
            kLv[2] = { L"Dom0Levels", L"Dom1Levels" }, kN[2] = { L"Dom0N", L"Dom1N" }, kCur[2] = { L"Dom0Cur", L"Dom1Cur" },
            kMax[2] = { L"Dom0LimMax", L"Dom1LimMax" }, kMin[2] = { L"Dom0LimMin", L"Dom1LimMin" },
            kSus[2] = { L"Dom0SustKHz", L"Dom1SustKHz" }, kSusL[2] = { L"Dom0SustLevel", L"Dom1SustLevel" };
        if (NT_SUCCESS(Scmi(3, &d, 1, o, 48, &n)) && n >= 4) {
            RegSet(h, kAttr[d], o[0]);
            RegSet(h, kSus[d], o[2]);
            RegSet(h, kSusL[d], o[3]);
            for (k = 0; k < 16 && n >= 5; k++) {
                UCHAR c = ((PUCHAR)&o[4 + k / 4])[k % 4];
                D->Name[k] = c; nm[k] = c;
                if (!c) break;
            }
            nm[k < 16 ? k : 16] = 0;
            RegStr(h, kName[d], nm);
        }
        // DESCRIBE_LEVELS: returns flags (num returned [11:0], remaining [31:16]) then entries of 3 (v3) or 4 (v4) words
        while (D->N < MAXLV) {
            ULONG ret, rem, stride, j;
            a[0] = d; a[1] = idx;
            if (!NT_SUCCESS(Scmi(4, a, 2, o, 48, &n)) || n < 1) break;
            ret = o[0] & 0xFFF; rem = o[0] >> 16;
            if (!ret) break;
            stride = (n - 1) / ret;
            if (stride < 3) break;
            for (j = 0; j < ret && D->N < MAXLV; j++) {
                D->L[D->N].Level = o[1 + j * stride];
                D->L[D->N].Power = o[2 + j * stride];
                D->L[D->N].Attr = o[3 + j * stride];
                D->N++;
            }
            idx += ret;
            if (!rem) break;
        }
        RegSet(h, kN[d], D->N);
        RegBin(h, kLv[d], D->L, D->N * sizeof(LV));
        if (NT_SUCCESS(Scmi(8, &d, 1, o, 48, &n)) && n) { D->Cur = D->Orig = o[0]; RegSet(h, kCur[d], o[0]); }
        if (NT_SUCCESS(Scmi(6, &d, 1, o, 48, &n)) && n >= 2) {
            D->LimMax = o[0]; D->LimMin = o[1];
            RegSet(h, kMax[d], o[0]); RegSet(h, kMin[d], o[1]);
        }
    }
    RegSet(h, L"NDom", gNDom);
}

// PERF_DESCRIBE_FASTCHANNEL (0xB) for msgs 5..8: dump raw reply + current u32 at chan address (read only)
typedef struct { ULONG Raw[11]; ULONG Val; } FCI;
static FCI gFc[2][4];
static volatile UCHAR *MapPage(ULONGLONG pa, volatile UCHAR **page);
static void QueryFc(HANDLE h)
{
    ULONG d, m, o[16], n, a[2];
    for (d = 0; d < gNDom; d++) for (m = 5; m <= 8; m++) {
        FCI *f = &gFc[d][m - 5];
        RtlZeroMemory(f, sizeof(*f));
        a[0] = d; a[1] = m;
        if (NT_SUCCESS(Scmi(0xB, a, 2, o, 16, &n))) {
            ULONG k;
            ULONGLONG pa;
            for (k = 0; k < n && k < 11; k++) f->Raw[k] = o[k];
            pa = ((ULONGLONG)o[3] << 32) | o[2];
            if (pa && RegGetD(h, L"FcMap", 0)) {
                volatile UCHAR *pg = NULL, *v = MapPage(pa, &pg);
                if (v) { f->Val = *(volatile ULONG *)v; MmUnmapIoSpace((PVOID)pg, 0x1000); }
            }
        } else f->Raw[10] = 0xEEEE0000 | (gLastStatus & 0xFFFF);
    }
    RegBin(h, L"FcInfo", gFc, sizeof(gFc));
}
static volatile UCHAR *MapPage(ULONGLONG pa, volatile UCHAR **page)
{
    PHYSICAL_ADDRESS a;
    a.QuadPart = (LONGLONG)(pa & ~0xFFFULL);
    *page = MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    return *page ? *page + (pa & 0xFFF) : NULL;
}

static NTSTATUS SetLevel(ULONG d, ULONG lv)
{
    ULONG a[2] = { d, lv }, o[4], n;
    NTSTATUS st = Scmi(7, a, 2, o, 4, &n);
    if (NT_SUCCESS(st)) gDom[d].Cur = lv;
    return st;
}

// per-cluster utilisation (0..100, busiest core) from SystemProcessorPerformanceInformation deltas
typedef struct { LARGE_INTEGER Idle, Kernel, User, Dpc, Intr; ULONG IntrCount; } SPPI;
NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG Class, PVOID Buf, ULONG Len, PULONG Ret);
static SPPI gPerf[8];
static BOOLEAN SampleCpus(void)
{
    ULONG r = 0;
    return NT_SUCCESS(ZwQuerySystemInformation(8, gPerf, sizeof(gPerf), &r));
}
static ULONG ClusterUtil(ULONG first, ULONG last, ULONGLONG *prevIdle, ULONGLONG *prevWall)
{
    ULONG c, maxU = 0;
    for (c = first; c <= last && c < 8; c++) {
        ULONGLONG idle = (ULONGLONG)gPerf[c].Idle.QuadPart;
        ULONGLONG wall = (ULONGLONG)gPerf[c].Kernel.QuadPart + (ULONGLONG)gPerf[c].User.QuadPart; // kernel includes idle
        if (prevWall[c] && wall > prevWall[c]) {
            ULONGLONG dw = wall - prevWall[c], di = idle - prevIdle[c];
            ULONG u = (di >= dw) ? 0 : (ULONG)(100 - (di * 100) / dw);
            if (u > maxU) maxU = u;
        }
        prevIdle[c] = idle; prevWall[c] = wall;
    }
    return maxU;
}

// pick the lowest level >= target (levels sorted ascending by value)
static ULONG PickLevel(DOM *D, ULONG target)
{
    ULONG i, best = D->L[D->N - 1].Level;
    for (i = 0; i < D->N; i++) if (D->L[i].Level >= target) { best = D->L[i].Level; break; }
    return best;
}

static void Worker(PVOID ctx)
{
    HANDLE h;
    OBJECT_ATTRIBUTES oa;
    ULONG mode, d, period, upPct, margin, it = 0, sets = 0;
    ULONGLONG prevIdle[8] = { 0 }, prevWall[8] = { 0 };
    LARGE_INTEGER wait;
    UNREFERENCED_PARAMETER(ctx);
    InitializeObjectAttributes(&oa, &gKey, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_ALL_ACCESS, &oa))) { PsTerminateSystemThread(STATUS_SUCCESS); return; }
    Query(h);
    mode = RegGetD(h, L"Mode", 0);
    period = RegGetD(h, L"GovPeriodMs", 50);
    upPct = RegGetD(h, L"GovUpPct", 80);
    margin = RegGetD(h, L"GovMarginPct", 125);
    if (period < 10) period = 10;
    RegSet(h, L"EffectiveMode", mode);
    if (mode == 3) QueryFc(h);
    if (mode == 5) {   // sample LEVEL_GET (message) 50x at 100 ms: histogram per domain
        ULONG hist[2][16] = { { 0 } }, k, o[4], n;
        for (k = 0; k < 50; k++) {
            LARGE_INTEGER dl; dl.QuadPart = -1000000LL;
            for (d = 0; d < gNDom; d++)
                if (NT_SUCCESS(Scmi(8, &d, 1, o, 4, &n)) && n && o[0] < 16) hist[d][o[0]]++;
            KeDelayExecutionThread(KernelMode, FALSE, &dl);
        }
        RegBin(h, L"Hist", hist, sizeof(hist));
    }
    if (mode == 4) {   // write Level0/Level1 into the LEVEL_SET fast channels, read back LEVEL_GET channels
        static const ULONGLONG kSet[2] = { 0x17842040ULL, 0x17842144ULL }, kGet[2] = { 0x16430118ULL, 0x16430120ULL };
        static const PCWSTR kL[2] = { L"Level0", L"Level1" }, kRb[2] = { L"FcGet0", L"FcGet1" }, kRs[2] = { L"FcSet0", L"FcSet1" };
        for (d = 0; d < 2; d++) {
            ULONG lv;
            volatile UCHAR *pg = NULL, *v;
            if (RegGet(h, kL[d], &lv) && (v = MapPage(kSet[d], &pg)) != NULL) {
                *(volatile ULONG *)v = lv; KeMemoryBarrier();
                RegSet(h, kRs[d], *(volatile ULONG *)v);
                MmUnmapIoSpace((PVOID)pg, 0x1000);
            }
        }
        {
            LARGE_INTEGER dl; dl.QuadPart = -200000LL; KeDelayExecutionThread(KernelMode, FALSE, &dl);
        }
        for (d = 0; d < 2; d++) {
            volatile UCHAR *pg = NULL, *v = MapPage(kGet[d], &pg);
            if (v) { RegSet(h, kRb[d], *(volatile ULONG *)v); MmUnmapIoSpace((PVOID)pg, 0x1000); }
        }
    }
    if (mode == 1) {
        static const PCWSTR kL[2] = { L"Level0", L"Level1" };
        for (d = 0; d < gNDom; d++) {
            ULONG lv;
            if (RegGet(h, kL[d], &lv)) RegSet(h, d ? L"Set1Status" : L"Set0Status", (ULONG)SetLevel(d, lv));
        }
    }
    RegSet(h, L"Msgs", gMsgs); RegSet(h, L"Timeouts", gTimeouts); RegSet(h, L"Errs", gErr); RegSet(h, L"LastScmiStatus", gLastStatus);
    if (mode != 2 || !gNDom || !gDom[0].N) { ZwClose(h); PsTerminateSystemThread(STATUS_SUCCESS); return; }

    // governor: target = max level * util * margin / 100 / 100 (schedutil-like), fast up / per-step down
    for (;;) {
        if (!SampleCpus()) goto wait;
        for (d = 0; d < gNDom; d++) {
            DOM *D = &gDom[d];
            ULONG util = d == 0 ? ClusterUtil(0, 5, prevIdle, prevWall) : ClusterUtil(6, 7, prevIdle, prevWall);
            ULONG maxLv = D->L[D->N - 1].Level, target, lv;
            target = (ULONG)(((ULONGLONG)maxLv * util * margin) / 10000ULL);
            if (util >= upPct) target = maxLv;
            lv = PickLevel(D, target);
            if (lv != D->Cur && NT_SUCCESS(SetLevel(d, lv))) sets++;
        }
        if (++it % (1000 / period) == 0) {
            RegSet(h, L"GovSets", sets);
            RegSet(h, L"Dom0Cur", gDom[0].Cur);
            if (gNDom > 1) RegSet(h, L"Dom1Cur", gDom[1].Cur);
            RegSet(h, L"Msgs", gMsgs); RegSet(h, L"Timeouts", gTimeouts); RegSet(h, L"Errs", gErr);
        }
wait:
        wait.QuadPart = -(LONGLONG)period * 10000LL;
        if (KeWaitForSingleObject(&gStop, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS) break;
    }
    // hand back: top level on every domain
    for (d = 0; d < gNDom; d++) if (gDom[d].N) (void)SetLevel(d, gDom[d].L[gDom[d].N - 1].Level);
    ZwClose(h);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static volatile UCHAR *Map(ULONGLONG pa)
{
    PHYSICAL_ADDRESS a;
    a.QuadPart = (LONGLONG)pa;
    return MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
}

static void Unload(PDRIVER_OBJECT d)
{
    UNREFERENCED_PARAMETER(d);
    KeSetEvent(&gStop, 0, FALSE);
    if (gThread) {
        KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(gThread);
    }
    if (gSh) MmUnmapIoSpace((PVOID)gSh, 0x1000);
    if (gDb) MmUnmapIoSpace((PVOID)gDb, 0x1000);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    HANDLE t;
    NTSTATUS st;
    d->DriverUnload = Unload;
    gKey.Buffer = gKeyBuf;
    gKey.MaximumLength = sizeof(gKeyBuf);
    RtlCopyUnicodeString(&gKey, reg);
    ExInitializeFastMutex(&gLock);
    gSh = Map(SHMEM_PA);
    gDb = Map(MBOX_TX_PA);
    if (!gSh || !gDb) return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeEvent(&gStop, NotificationEvent, FALSE);
    st = PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
    if (NT_SUCCESS(st)) {
        ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &gThread, NULL);
        ZwClose(t);
    }
    return st;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
