// nxaudio: the hardware side. Two AW88261 speaker amplifiers on the I2C hub (SE 0x98C000, 0x35 = right, 0x34 = left), fed over the
// primary I2S by the ADSP, which plays from a buffer in RAM (AudioReach graph over the GPR channel that nxbatt carries).
// Everything here runs at PASSIVE_LEVEL except GprRx.
#include "../nxgpr_if.h"
#include "log.inc"

// Plain ldr/str only: the hypervisor emulates the apps SMMU and answers any other form (post-increment, pairs) with a bus error.
static ULONG Rd(volatile UCHAR *b, ULONG o) { ULONG v; __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(b + o) : "memory"); return v; }
static void Wr(volatile UCHAR *b, ULONG o, ULONG v) { __asm__ volatile("str %w0, [%1]\n\tdsb sy" : : "r"(v), "r"(b + o) : "memory"); }
static volatile UCHAR *Map(ULONGLONG pa, ULONG n) { PHYSICAL_ADDRESS p; p.QuadPart = (LONGLONG)pa; return (volatile UCHAR *)MmMapIoSpaceEx(p, n, PAGE_READWRITE | PAGE_NOCACHE); }
static void MsWait(ULONG ms) { LARGE_INTEGER t; t.QuadPart = -10000LL * ms; KeDelayExecutionThread(KernelMode, FALSE, &t); }

/* ---------- I2C ---------- */
static volatile UCHAR *gGcc, *gSe, *gPins;                      // GCC 0x100000, SE 0x98C000, TLMM pins 70..71 and 126..129
#define TLMM_PA 0x0F100000ULL
static FAST_MUTEX gI2cMx;
static BOOLEAN PinSet(ULONG pin, ULONG cfg)
{
    volatile UCHAR *p = Map(TLMM_PA + 0x1000ULL * pin, 0x1000);
    ULONG was;
    if (!p) return FALSE;
    was = Rd(p, 0);
    Wr(p, 0, cfg);
    Log("pin %u: %x -> %x (reads %x)", pin, was, cfg, Rd(p, 0));
    MmUnmapIoSpace((PVOID)p, 0x1000);
    return TRUE;
}
static BOOLEAN I2cUp(void)
{
    static const ULONG pack[4] = { 0xFE, 0x1FE, 0x2FE, 0x3FF };
    ULONG i, fw;
    if (gSe) return TRUE;
    gGcc = Map(0x100000, 0x60000);
    if (!gGcc) return FALSE;
    Wr(gGcc, 0x52008, Rd(gGcc, 0x52008) | 0x2180);              // votes: hub ahb, core, engine 3
    for (i = 0; i < 100 && (Rd(gGcc, 0x17058) >> 31); i++) KeStallExecutionProcessor(20);
    if (Rd(gGcc, 0x17058) >> 31 || Rd(gGcc, 0x23004) >> 31) { Log("i2c clock is off: %x %x", Rd(gGcc, 0x17058), Rd(gGcc, 0x23004)); return FALSE; }
    PinSet(70, 0x7); PinSet(71, 0x7);                           // function 1, pull-up, 2 mA
    gSe = Map(0x98C000, 0x4000);
    if (!gSe) return FALSE;
    fw = Rd(gSe, 0x68);
    if (((fw >> 8) & 0xFF) != 3) { Log("i2c engine has firmware %x", fw); MmUnmapIoSpace((PVOID)gSe, 0x4000); gSe = NULL; return FALSE; }
    Wr(gSe, 0x28, Rd(gSe, 0x28) | 0x7F);
    Wr(gSe, 0xE30, Rd(gSe, 0xE30) | 0xF);
    Wr(gSe, 0x24, 0x7F); Wr(gSe, 0x20, 1);
    Wr(gSe, 0x618, 0xFFFFFFFF); Wr(gSe, 0x648, 0xFFFFFFFF);
    Wr(gSe, 0xE18, 0); Wr(gSe, 0xE1C, 0xF); Wr(gSe, 0x258, 0);  // FIFO, no DMA
    Wr(gSe, 0x614, 0x0C007F7F | (1u << 30));
    Wr(gSe, 0x260, pack[0] | (pack[1] << 10)); Wr(gSe, 0x264, pack[2] | (pack[3] << 10));
    Wr(gSe, 0x284, pack[0] | (pack[1] << 10)); Wr(gSe, 0x288, pack[2] | (pack[3] << 10));
    Wr(gSe, 0x254, 0);
    Wr(gSe, 0x7C, 0); Wr(gSe, 0x48, (2 << 4) | 1); Wr(gSe, 0x278, (5 << 20) | (12 << 10) | 24);    // 400 kHz from 19.2 MHz
    Wr(gSe, 0x80C, 0); Wr(gSe, 0x810, 1); Wr(gSe, 0x814, 14);
    return TRUE;
}
// one transfer of up to 4 bytes; stop = release the bus afterwards
static BOOLEAN I2cOne(UCHAR addr, BOOLEAN read, UCHAR *d, ULONG n, BOOLEAN stop)
{
    ULONG st = 0, i, w = 0, k;
    LARGE_INTEGER fr;
    LONGLONG end = KeQueryPerformanceCounter(&fr).QuadPart;
    end += fr.QuadPart / 100;                                   // 10 ms
    Wr(gSe, 0x618, 0xFFFFFFFF);
    Wr(gSe, read ? 0x270 : 0x26C, n);
    Wr(gSe, 0x600, ((read ? 2u : 1u) << 27) | ((ULONG)addr << 9) | (stop ? 0 : 4));
    if (!read) { for (i = 0; i < n; i++) w |= (ULONG)d[i] << (8 * i); Wr(gSe, 0x700, w); }
    for (;;) {
        st = Rd(gSe, 0x610);
        if (st & 0x3C2E) break;                                 // overrun, illegal, failure, abort, gp irq 1..4
        if (st & 1) break;
        if (KeQueryPerformanceCounter(NULL).QuadPart > end) break;
        KeStallExecutionProcessor(3);
    }
    if ((st & 1) && !(st & 0x3C2E)) {
        if (read) {
            for (k = 0; k < 20 && !(Rd(gSe, 0x804) & 0x1FFFFFF); k++) KeStallExecutionProcessor(5);
            w = Rd(gSe, 0x780);
            for (i = 0; i < n; i++) d[i] = (UCHAR)(w >> (8 * i));
        }
        Wr(gSe, 0x618, st);
        return TRUE;
    }
    Wr(gSe, 0x604, 2);                                          // abort
    for (k = 0; k < 200 && !(Rd(gSe, 0x610) & 0x20); k++) KeStallExecutionProcessor(10);
    Wr(gSe, 0x618, 0xFFFFFFFF);
    Log("i2c %02x %s failed: status %x bus %x", addr, read ? "read" : "write", st, Rd(gSe, 0x908));
    return FALSE;
}
static BOOLEAN AmpWr(UCHAR a, UCHAR r, USHORT v)
{
    UCHAR b[3] = { r, (UCHAR)(v >> 8), (UCHAR)v };
    BOOLEAN ok;
    ExAcquireFastMutex(&gI2cMx); ok = gSe && I2cOne(a, FALSE, b, 3, TRUE); ExReleaseFastMutex(&gI2cMx);
    return ok;
}
static LONG AmpRd(UCHAR a, UCHAR r)
{
    UCHAR b[2] = { 0, 0 };
    BOOLEAN ok;
    ExAcquireFastMutex(&gI2cMx); ok = gSe && I2cOne(a, FALSE, &r, 1, FALSE) && I2cOne(a, TRUE, b, 2, TRUE); ExReleaseFastMutex(&gI2cMx);
    return ok ? (b[0] << 8) | b[1] : -1;
}
static BOOLEAN AmpBits(UCHAR a, UCHAR r, USHORT mask, USHORT v)
{
    LONG w = AmpRd(a, r);
    return w >= 0 && AmpWr(a, r, (USHORT)((w & ~mask) | (v & mask)));
}

/* ---------- SMMU: let the ADSP's two stream ids use the same one-to-one table as the storage controller ---------- */
#define SID_A 0x1001
#define SID_B 0x1041
static BOOLEAN SmmuAdsp(BOOLEAN write)
{
    static const ULONG want[2] = { 0x80000000 | (0x80u << 16) | SID_A, 0x80000000 | (0x20u << 16) | SID_B };
    volatile UCHAR *g = Map(0x15000000, 0x2000);
    ULONG n, i, k, freeI;
    BOOLEAN ok = TRUE;
    if (!g) return FALSE;
    n = min(Rd(g, 0x20) & 0xFF, 128u);
    for (k = 0; k < 2; k++) {
        BOOLEAN have = FALSE;
        freeI = ~0u;
        for (i = 0; i < n; i++) {
            ULONG s = Rd(g, 0x800 + 4 * i), id = want[k] & 0x7FFF;
            if (!(s >> 31)) { if (freeI == ~0u) freeI = i; continue; }
            if (k == 0 && !write) Log("smmu %u: %x -> %x", i, s, Rd(g, 0xC00 + 4 * i));
            if (((id ^ s) & 0x7FFF & ~((s >> 16) & 0x7FFF)) == 0) { have = TRUE; Log("smmu: stream %x is entry %u: %x -> %x", id, i, s, Rd(g, 0xC00 + 4 * i)); }
        }
        if (have) continue;
        if (!write || freeI == ~0u) { ok = FALSE; continue; }
        Wr(g, 0xC00 + 4 * freeI, 1);                            // context bank 1
        Wr(g, 0x800 + 4 * freeI, want[k]);
        if (Rd(g, 0x800 + 4 * freeI) != want[k] || Rd(g, 0xC00 + 4 * freeI) != 1) ok = FALSE;
        Log("smmu: entry %u = %x -> %x", freeI, Rd(g, 0x800 + 4 * freeI), Rd(g, 0xC00 + 4 * freeI));
    }
    MmUnmapIoSpace((PVOID)g, 0x2000);
    return ok;
}

/* ---------- GPR ---------- */
#define PORT_ME 0x3001
#define IID_APM 1
#define IID_PRM 2
static NXGPR_LINK gLink;
static PCALLBACK_OBJECT gCbObj;
static PVOID gCbReg;
static KEVENT gRsp;
static FAST_MUTEX gCmdMx;
static ULONG gTok, gRspOp, gRspLen, gRspBuf[16];
static volatile ULONG gWaitTok;
static ULONG gCmd[512];
static void (*gOnDone)(ULONG token, ULONG status);
static void (*gOnRead)(ULONG token, ULONG status, ULONG bytes);  // a piece of recorded sound came back
static void GprRx(PVOID ctx, const ULONG *p, ULONG len)
{
    UNREFERENCED_PARAMETER(ctx);
    if (len < 24) return;
    if (p[5] == 0x05001004 || p[5] == 0x05001000) { if (gOnDone) gOnDone(p[4], len >= 40 ? p[9] : ~0u); return; }
    if (p[5] == 0x05001005) { if (gOnRead) gOnRead(p[4], len >= 28 ? p[6] : ~0u, len >= 44 ? p[10] : 0); return; }
    if (gWaitTok && p[4] == gWaitTok) {
        gRspOp = p[5]; gRspLen = min(len - 24, (ULONG)sizeof(gRspBuf));
        RtlCopyMemory(gRspBuf, p + 6, gRspLen);
        gWaitTok = 0;
        KeSetEvent(&gRsp, 0, FALSE);
        return;
    }
    Log("gpr: op %x token %x from %x, %u bytes: %x %x %x", p[5], p[4], p[2], len, len > 24 ? p[6] : 0, len > 28 ? p[7] : 0, len > 32 ? p[8] : 0);
}
static VOID GprNote(PVOID c, PVOID a1, PVOID a2) { UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(a2); if (a1 == NXGPR_GONE) Log("gpr: channel gone"); }
static BOOLEAN GprUp(void)
{
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    if (gLink.Up) return TRUE;
    RtlInitUnicodeString(&n, NXGPR_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!gCbObj) {
        if (!NT_SUCCESS(ExCreateCallback(&gCbObj, &oa, TRUE, TRUE))) return FALSE;
        gCbReg = ExRegisterCallback(gCbObj, GprNote, NULL);
    }
    gLink.Size = sizeof(gLink); gLink.Rx = GprRx;
    ExNotifyCallback(gCbObj, NXGPR_GET, &gLink);
    return gLink.Up != 0;
}
static void GprDown(void)
{
    if (gCbObj) {
        ExNotifyCallback(gCbObj, NXGPR_PUT, &gLink);
        if (gCbReg) ExUnregisterCallback(gCbReg);
        ObDereferenceObject(gCbObj); gCbObj = NULL; gCbReg = NULL;
    }
}
// header + optional command header (inline payload)
static ULONG *PktStart(ULONG *p, ULONG dst, ULONG op, ULONG payload, BOOLEAN cmdh)
{
    ULONG size = 24 + (cmdh ? 16 : 0) + payload;
    RtlZeroMemory(p, size);
    p[0] = (6 << 4) | (size << 8); p[1] = 2 | (3 << 8);
    p[2] = PORT_ME; p[3] = dst; p[5] = op;
    if (cmdh) { p[9] = payload; return p + 10; }
    return p + 6;
}
// sends gCmd and waits for the answer; status, or 0xFFFFxxxx when none came
static ULONG Cmd(const char *what)
{
    LARGE_INTEGER t;
    ULONG op = gCmd[5], st;
    if (!GprUp()) return 0xFFFF0001;
    KeClearEvent(&gRsp);
    if (!++gTok) gTok = 1;
    gCmd[4] = 0x40000000 | gTok;
    gWaitTok = gCmd[4];
    if (!gLink.Send(gLink.X, gCmd, gCmd[0] >> 8)) { gWaitTok = 0; return 0xFFFF0002; }
    t.QuadPart = -10000LL * 3000;
    if (KeWaitForSingleObject(&gRsp, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT) { gWaitTok = 0; Log("adsp: %s (%x): no answer", what, op); return 0xFFFF0003; }
    st = gRspOp == 0x02001005 ? gRspBuf[1] : gRspOp == 0x02001001 || gRspOp == 0x02001007 ? 0 : gRspOp == 0x02001002 || gRspOp == 0x02001003 ? gRspBuf[2] : gRspBuf[0];
    if (st) Log("adsp: %s (%x): answer %x, %x %x %x", what, op, gRspOp, gRspBuf[0], gRspBuf[1], gRspBuf[2]);
    return st;
}
static ULONG *Param(ULONG *p, ULONG iid, ULONG id, ULONG size) { p[0] = iid; p[1] = id; p[2] = size; p[3] = 0; return p + 4; }
static ULONG SpfState(void)
{
    PktStart(gCmd, IID_APM, 0x01001021, 0, FALSE);
    if (Cmd("state") >= 0xFFFF0000) return 0;
    return gRspBuf[0];                                          // 1 = ready
}
static ULONG PrmCore(ULONG id, BOOLEAN on)
{
    ULONG *q = PktStart(gCmd, IID_PRM, on ? 0x0100100F : 0x01001010, 20, TRUE);
    q = Param(q, IID_PRM, 0x08001032, 4); q[0] = id;
    return Cmd("lpass core");
}
static LONG gCoreN, gFastN;                                     // speakers and microphone share these
static ULONG CoreVote(BOOLEAN on)
{
    if (on) return gCoreN++ ? 0 : PrmCore(1, TRUE);
    return gCoreN > 0 && --gCoreN == 0 ? PrmCore(1, FALSE) : 0;
}
static void FastVote(BOOLEAN on)
{
    if (on) { if (!gFastN++ && gLink.Up) gLink.Fast(gLink.X, TRUE); }
    else if (gFastN > 0 && --gFastN == 0 && gLink.Up) gLink.Fast(gLink.X, FALSE);
}
static ULONG PrmClkId(ULONG id, ULONG hz)                       // 0 = off
{
    ULONG *q = PktStart(gCmd, IID_PRM, hz ? 0x0100100F : 0x01001010, hz ? 36 : 24, TRUE);
    q = Param(q, IID_PRM, 0x0800102C, hz ? 20 : 8);
    q[0] = 1; q[1] = id;
    if (hz) { q[2] = hz; q[3] = 1; q[4] = 0; }
    return Cmd("clock");
}
static ULONG PrmClk(ULONG hz) { return PrmClkId(0x100, hz); }   // primary I2S bit clock

/* ---------- the graph: RAM -> decoder -> converter -> I2S ---------- */
#define SG 0x4100
#define CONT_A 0x5100
#define CONT_B 0x5101
#define M_SHM 0x6100
#define M_DEC 0x6101
#define M_CNV 0x6102
#define M_I2S 0x6103
#define RATE 48000
static ULONG *PutCont(ULONG *q, ULONG id, ULONG cap, ULONG pos, ULONG stack)
{
    *q++ = id; *q++ = 4;
    *q++ = 0x08001011; *q++ = 8; *q++ = 1; *q++ = cap;
    *q++ = 0x08001012; *q++ = 4; *q++ = pos;
    *q++ = 0x08001013; *q++ = 4; *q++ = stack;
    *q++ = 0x08001014; *q++ = 4; *q++ = 2;                      // ADSP
    return q;
}
static ULONG gSdLine = 2;                                       // I2S data line: 1 = SD0 (gpio127), 2 = SD1 (gpio128)
static ULONG gInter = 3, gCapA = 0x0B001001, gCapB = 0x0B001001, gStack = 8192, gPosA = 1, gPosB = 4, gInA = 0, gOutB = 0, gPerf = 1;      // to try variants without a new build
static ULONG gMod[4] = { 0x07001000, 0x07001005, 0x07001003, 0x0700100A };
static ULONG gNA = 3, gNB = 1;                                  // modules in the first and in the second container
// a second, separate graph (recording) is described the same way
typedef struct { ULONG sg, contA, contB, iid, nA, nB, capA, capB, posA, posB, dir, scen, mod[4]; } GRAPH;
static ULONG GraphOpenG(const GRAPH *g)
{
    ULONG *q = PktStart(gCmd, IID_APM, 0x01001000, 1024, TRUE), *b = q, *p, n, all = g->nA + g->nB;
    // sub-graph
    p = q; q += 4; *q++ = 1;
    *q++ = g->sg; *q++ = 3;
    *q++ = 0x0800100E; *q++ = 4; *q++ = gPerf;                  // 1 low power, 2 low latency
    *q++ = 0x0800100F; *q++ = 4; *q++ = g->dir;                 // 1 record, 2 playback
    *q++ = 0x08001010; *q++ = 4; *q++ = g->scen;                // 1 audio playback, 2 audio record
    while ((q - b) & 1) q++;
    Param(p, IID_APM, 0x08001001, (ULONG)(q - p - 4) * 4);
    // containers
    p = q; q += 4; *q++ = (g->nA != 0) + (g->nB != 0);
    if (g->nA) q = PutCont(q, g->contA, g->capA, g->posA, gStack);
    if (g->nB) q = PutCont(q, g->contB, g->capB, g->posB, gStack);
    while ((q - b) & 1) q++;
    Param(p, IID_APM, 0x08001000, (ULONG)(q - p - 4) * 4);
    // modules
    p = q; q += 4; *q++ = (g->nA != 0) + (g->nB != 0);
    for (n = 0; n < all; n++) {
        if (n == 0 && g->nA) { *q++ = g->sg; *q++ = g->contA; *q++ = g->nA; }
        if (n == g->nA) { *q++ = g->sg; *q++ = g->contB; *q++ = g->nB; }
        *q++ = g->mod[n]; *q++ = g->iid + n;
    }
    while ((q - b) & 1) q++;
    Param(p, IID_APM, 0x08001002, (ULONG)(q - p - 4) * 4);
    // ports
    p = q; q += 4; *q++ = all;
    for (n = 0; n < all; n++) { *q++ = g->iid + n; *q++ = 1; *q++ = 0x08001015; *q++ = 8; *q++ = n ? 1 : gInA; *q++ = n < all - 1 ? 1 : gOutB; }
    while ((q - b) & 1) q++;
    Param(p, IID_APM, 0x08001003, (ULONG)(q - p - 4) * 4);
    // connections: out port 1 -> in port 2
    if (all > 1) {
        p = q; q += 4; *q++ = all - 1;
        for (n = 0; n < all - 1; n++) { *q++ = g->iid + n; *q++ = 1; *q++ = g->iid + n + 1; *q++ = 2; }
        while ((q - b) & 1) q++;
        Param(p, IID_APM, 0x08001004, (ULONG)(q - p - 4) * 4);
    }
    n = (ULONG)(q - b) * 4;
    gCmd[9] = n; gCmd[0] = (6 << 4) | ((40 + n) << 8);
    return Cmd("open graph");
}
static ULONG GraphOpen(void)
{
    GRAPH g = { SG, CONT_A, CONT_B, M_SHM, gNA, gNB, gCapA, gCapB, gPosA, gPosB, 2, 1, { gMod[0], gMod[1], gMod[2], gMod[3] } };
    return GraphOpenG(&g);
}
static ULONG GraphOpS(ULONG sg, ULONG op, const char *what)                // 1 prepare, 2 start, 3 stop, 4 close, 5 flush
{
    ULONG *q = PktStart(gCmd, IID_APM, 0x01001000 + op, 24, TRUE);
    q = Param(q, IID_APM, 0x08001005, 8);
    q[0] = 1; q[1] = sg;
    return Cmd(what);
}
static ULONG GraphOp(ULONG op, const char *what) { return GraphOpS(SG, op, what); }
static ULONG SetPcm(ULONG iid, ULONG bits, ULONG inter)
{
    ULONG *q = PktStart(gCmd, IID_APM, 0x01001006, 48, TRUE);
    USHORT *h;
    q = Param(q, iid, 0x08001008, 32);
    q[0] = 1; q[1] = 0x09001000; q[2] = 20;
    h = (USHORT *)(q + 3);
    h[0] = (USHORT)bits; h[1] = 1; h[2] = (USHORT)bits; h[3] = (USHORT)(bits - 1); h[4] = 1; h[5] = (USHORT)inter; h[6] = 0; h[7] = 2;
    ((UCHAR *)(h + 8))[0] = 1; ((UCHAR *)(h + 8))[1] = 2;
    return Cmd("pcm format");
}
static ULONG GraphFormats(ULONG inBits)
{
    ULONG *q, st;
    USHORT *h;
    // what lies in RAM
    q = PktStart(gCmd, M_SHM, 0x01001006, 48, TRUE);
    q = Param(q, M_SHM, 0x0800100C, 32);
    q[0] = 1; q[1] = 0x09001000; q[2] = 20;
    q[3] = RATE; h = (USHORT *)(q + 4);
    h[0] = (USHORT)inBits; h[1] = 1; h[2] = (USHORT)inBits; h[3] = (USHORT)(inBits - 1); h[4] = 1; h[5] = 2;
    ((UCHAR *)(h + 6))[0] = 1; ((UCHAR *)(h + 6))[1] = 2;
    if ((st = Cmd("ram format")) != 0) return st;
    if ((st = SetPcm(M_DEC, inBits, gInter)) != 0) return st;
    if ((st = SetPcm(M_CNV, 32, gInter)) != 0) return st;
    // I2S: primary, data line 0, we make the word clock; 48 kHz, 32 bits, 2 channels
    q = PktStart(gCmd, IID_APM, 0x01001006, 32 + 32 + 24, TRUE);
    q = Param(q, M_I2S, 0x08001019, 16); q[0] = 0; q[1] = 0; q[2] = gSdLine | (1 << 16); q += 4;
    q = Param(q, M_I2S, 0x08001017, 16); q[0] = RATE; q[1] = 32 | (2 << 16); q[2] = 1; q += 4;
    q = Param(q, M_I2S, 0x08001018, 8); q[0] = 1;
    return Cmd("i2s format");
}
static ULONG gMapH;                                             // the ADSP's handle for our buffer
static ULONG ShmMapH(ULONG *h, ULONGLONG pa, ULONG size)
{
    ULONG *q = PktStart(gCmd, IID_APM, 0x0100100C, 20, FALSE), st;
    q[0] = 3 | (1 << 16); q[1] = 0;
    q[2] = (ULONG)pa; q[3] = (SID_A & 0xF) | (ULONG)(pa >> 32); q[4] = (size + 0xFFF) & ~0xFFFu;
    st = Cmd("map memory");
    if (!st && gRspOp == 0x02001001) *h = gRspBuf[0]; else if (!st) st = 0xFFFF0004;
    return st;
}
static ULONG ShmMap(ULONGLONG pa, ULONG size) { return ShmMapH(&gMapH, pa, size); }
static ULONG ShmUnmapH(ULONG *h)
{
    ULONG *q = PktStart(gCmd, IID_APM, 0x0100100D, 4, FALSE), st;
    q[0] = *h; *h = 0;
    st = Cmd("unmap memory");
    return st;
}
static ULONG ShmUnmap(void) { return ShmUnmapH(&gMapH); }
static BOOLEAN ShmPlay(ULONGLONG pa, ULONG size, ULONG token)   // queue one piece; any IRQL <= DISPATCH
{
    ULONG k[17];
    ULONG *q = PktStart(k, M_SHM, 0x0400100A, 44, FALSE);
    k[4] = token;
    q[0] = (ULONG)pa; q[1] = (SID_A & 0xF) | (ULONG)(pa >> 32); q[2] = gMapH; q[3] = size;
    return gLink.Up && gLink.Send(gLink.X, k, sizeof(k));
}

/* ---------- amplifiers ---------- */
static const UCHAR gAmp[2] = { 0x35, 0x34 };
static USHORT gAmpCfg[2][64][2];                                // register, value: from Awinic's own file for this phone
static ULONG gAmpN[2];
static BOOLEAN gAmpOk[2];
// aw882xx_acf.bin: entries of 64 bytes from 0x50: type, name, device, ..., profile, ..., length, offset; data: 60 byte header, count, pairs
static BOOLEAN AmpFile(PCWSTR path)
{
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE f;
    UCHAR *d;
    ULONG len, i, k;
    LARGE_INTEGER zero = { 0 };
    RtlInitUnicodeString(&n, path);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenFile(&f, GENERIC_READ | SYNCHRONIZE, &oa, &io, FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT))) { Log("no amplifier file"); return FALSE; }
    d = (UCHAR *)ExAllocatePool2(POOL_FLAG_PAGED, 8192, 'uAXN');
    if (d && NT_SUCCESS(ZwReadFile(f, NULL, NULL, NULL, &io, d, 8192, &zero, NULL))) {
        len = (ULONG)io.Information;
        for (i = 0; i < 16 && 0x50 + 64 * (i + 1) <= len; i++) {
            UCHAR *e = d + 0x50 + 64 * i;
            ULONG dev = *(USHORT *)(e + 20), prof = *(USHORT *)(e + 26), l = *(ULONG *)(e + 32), o = *(ULONG *)(e + 36), c;
            if (*(ULONG *)e != 2 || RtlCompareMemory(e + 4, "aw88261", 8) != 8 || dev > 1 || prof) continue;
            if (o > len || l > len - o || l < 68) break;
            c = *(ULONG *)(d + o + 60);
            if (c > 63 || 64 + 4 * c > l) break;
            for (k = 0; k < c; k++) { gAmpCfg[dev][k][0] = *(USHORT *)(d + o + 64 + 4 * k); gAmpCfg[dev][k][1] = *(USHORT *)(d + o + 66 + 4 * k); }
            gAmpN[dev] = c;
        }
    }
    if (d) ExFreePoolWithTag(d, 'uAXN');
    ZwClose(f);
    Log("amplifier file: %u and %u registers", gAmpN[0], gAmpN[1]);
    return gAmpN[0] && gAmpN[1];
}
// reset and load the settings; the amplifier stays off and silent
static BOOLEAN AmpInit(ULONG n)
{
    UCHAR a = gAmp[n];
    ULONG i;
    LONG id = AmpRd(a, 0), h, l, isn, vsn;
    BOOLEAN orM = FALSE;
    gAmpOk[n] = FALSE;
    if (id != 0x2113) { Log("amplifier %02x: chip id %x", a, id); return FALSE; }
    AmpWr(a, 0, 0x55AA); MsWait(3);
    AmpWr(a, 0x73, 0x1D40); MsWait(4);
    for (i = 0; i < gAmpN[n]; i++) {
        ULONG r = gAmpCfg[n][i][0], v = gAmpCfg[n][i][1];
        if (r == 3) v = 0xFFFF;                                 // no interrupts
        if (r == 4) v |= 0x103;                                 // stay powered down, amplifier off, muted
        if (r == 5) v |= 0x3FF;                                 // volume at the bottom
        if (r == 0x14) orM = (v & 8) != 0;
        if (r == 0x50 || r > 0x71) continue;
        if (!AmpWr(a, (UCHAR)r, (USHORT)v)) return FALSE;
    }
    // current/voltage sensing trim from the chip's own fuses
    h = AmpRd(a, 0x78); l = AmpRd(a, 0x7C); isn = (orM ? h | l : h & l) & 0x3FF; if (isn & 0x200) isn -= 0x400;
    h = AmpRd(a, 0x79); l = AmpRd(a, 0x7D); vsn = (orM ? h | l : h & l) & 0x3FF; if (vsn & 0x200) vsn -= 0x400;
    if (1000 + vsn > 0) AmpWr(a, 0x50, (USHORT)(8192 * (1000 + isn) / (1000 + vsn)));
    h = AmpRd(a, 0x79); l = AmpRd(a, 0x7D);
    Log("amplifier %02x: loaded, trim %d %d, fuse %x, control %x i2s %x", a, isn, vsn, (orM ? h | l : h & l) & 0x7C00, AmpRd(a, 4), AmpRd(a, 6));
    gAmpOk[n] = TRUE;
    return TRUE;
}
// volume: attenuation in 1/8 dB
static void AmpVol(ULONG n, ULONG att) { att = min(att, 720u); AmpBits(gAmp[n], 5, 0x3FF, (USHORT)(((att / 48) << 6) | (att % 48))); }
static BOOLEAN AmpOn(ULONG n, ULONG att)                        // the I2S clocks must run already
{
    UCHAR a = gAmp[n];
    LONG s = 0;
    ULONG i;
    if (!gAmpOk[n]) return FALSE;
    AmpBits(a, 4, 1, 0); MsWait(3);
    for (i = 0; i < 12; i++) { s = AmpRd(a, 1); if (s >= 0 && (s & 0x11) == 0x11) break; MsWait(2); }
    if ((s & 0x11) != 0x11) { Log("amplifier %02x: no I2S clock, status %x", a, s); AmpBits(a, 4, 1, 1); return FALSE; }
    AmpBits(a, 4, 2, 0); MsWait(2);
    for (i = 0; i < 12; i++) { s = AmpRd(a, 1); if (s >= 0 && (s & 0x311) == 0x311) break; MsWait(2); }
    if ((s & 0x311) != 0x311) { Log("amplifier %02x: did not start, status %x", a, s); AmpBits(a, 4, 3, 3); return FALSE; }
    AmpVol(n, att);
    AmpBits(a, 4, 0x4100, 0);                                   // unmute
    AmpRd(a, 2);
    Log("amplifier %02x: on, status %x, volume -%u/8 dB", a, s, att);
    return TRUE;
}
static void AmpOff(ULONG n)
{
    UCHAR a = gAmp[n];
    if (!gAmpOk[n]) return;
    AmpBits(a, 5, 0x3FF, 0x3FF);
    AmpBits(a, 4, 0x100, 0x100); MsWait(2);
    AmpBits(a, 4, 2, 2); AmpBits(a, 4, 1, 1);
}
static void HwInit(void)
{
    ExInitializeFastMutex(&gI2cMx); ExInitializeFastMutex(&gCmdMx);
    KeInitializeEvent(&gRsp, SynchronizationEvent, FALSE);
}
static void HwClose(void)
{
    if (gSe) { MmUnmapIoSpace((PVOID)gSe, 0x4000); gSe = NULL; }
    if (gGcc) { MmUnmapIoSpace((PVOID)gGcc, 0x60000); gGcc = NULL; }
}
