// NX789J GPU bring-up probe (Adreno 830 / SM8750). Plain kernel driver, demand start, never a display driver.
// Everything happens once inside DriverEntry; nothing is mapped or powered after it returns.
//   Stage 0: touches no hardware.
//   Stage 1: reads four GCC registers (always powered).
//   Stage 2: GPLL0 votes, then CX power switch on, reads GPUCC state, CX off again.
//   Stage 3: stage 2 + PLL0, GMU/hub clocks, GMU crystal counter measured, everything back as it was found.
//   Stage 4: stage 3 + reads the GPU SMMU's identity and first stream/context entries (no SMMU write).
//   Stage 5: stage 4 + GMU firmware into its TCMs and RAM with the GMU held in reset, page tables, SMMU context 1 for
//            stream 5, everything read back, then undone. The GMU never runs.
//   Stage 6: stage 5 + secure call, GMU out of reset, message queues up, then the ordered stop and the same undo.
//   Stage 7: stage 6 + speed and bus tables sent to the GMU, GMU told to start its work, then slumber and stop.
//   Stage 8: stage 7 + the 3D core powered by the GMU at its lowest speed for 100 ms under a temperature watch, off again.
//   Stage 9: stage 8 + the core's own memory (SMMU context 0, streams 0 and 1), set-up registers, its command processor
//            started and initialized from a ring.
//   Stage 10: stage 9 + Qualcomm's signed ZAP image checked and run by the secure world, secure mode left, one word
//            written to memory by the core. ZAP is loaded once per boot and never handed back.
//   Stage 11: stage 10, then the GPU stays on, \\.\nxgpu takes jobs from administrators' programs (live.inc) and a watch thread
//            switches everything off on heat, hang, bad access or lost power. Unload and Windows shutdown stop it too.
// Service key: Stage (DWORD, default 0), Arm (DWORD). Stages 1..11 run only if Arm == Stage; Arm is deleted and the hive
// flushed before the first hardware access, so a crash can never repeat itself at the next start.
// Out: Mark (last step begun, flushed before each risky step), Result (0 ok, else step that failed), Hz, UndoOk,
// Rec (ULONG pairs: address, value).
// Register facts: gpucc-sun.c / gcc-sun.c names in comments; order as proven on this phone (gpu\READINESS-20261226.md).
#include <ntifs.h>
#include "nxgpu_tables.h"
#include "nxgpu_core.h"
#include "bb.h"

#define NXGPU_VER 0x00072B00

typedef struct { ULONG base, size; UCHAR from, wfrom; volatile UCHAR *va; } WIN;
// The only physical pages this driver can reach: mapped from stage "from", writable from stage "wfrom" (99 = never).
// Anything else -> refused (reads 0xDEAD0000, writes dropped, Result |= 0x1000).
static WIN gWin[] = {
    { 0x00152000, 0x1000, 1, 2, NULL },     // GCC: APCS clock votes
    { 0x00171000, 0x1000, 1, 2, NULL },     // GCC: GPU bus clocks
    { 0x03D90000, 0xA000, 2, 2, NULL },     // GPUCC
    { 0x03D68000, 0x1000, 3, 8, NULL },     // GX clock controller: GX power switch (written only if the GMU leaves it on)
    { 0x03D7E000, 0x1000, 3, 5, NULL },     // GMU: always-on counter, processor reset
    { 0x03DA0000, 0x40000, 4, 5, NULL },    // GPU SMMU
    { 0x03D6D000, 0x8000, 5, 5, NULL },     // GMU ITCM + DTCM
    { 0x03D7D000, 0x1000, 6, 6, NULL },     // GMU: cache and bus setup, power interface
    { 0x03D8E000, 0x1000, 6, 6, NULL },     // GMU always-on part: interrupts, fence, RPMh channel requests
    { 0x03D0F000, 0x1000, 6, 6, NULL },     // GBIF: the GPU block's bus interface
    { 0x03D50000, 0x3000, 6, 99, NULL },    // RSCC: the GMU's RPMh channel (status only)
    { 0x03D7F000, 0x1000, 8, 8, NULL },     // GMU: power counters (how busy the 3D core is)
    { 0x00406000, 0x1000, 7, 7, NULL },     // doorbells between the chip's processors
    { 0x0C300000, 0x1000, 7, 7, NULL },     // mailbox of the power processor (AOP)
    { 0x0C22A000, 0x1000, 7, 99, NULL },    // TSENS block 2: the GPU's temperature sensors
    { 0x03D00000, 0x3000, 8, 99, NULL },    // 3D core status, read only while the GMU grants it power
    { 0x03D00000, 0x40000, 9, 9, NULL },    // 3D core registers, touched only through Cr/Cw below
};
static ULONG gStage, gResult;

#define GCC_VOTE     0x00152000     // bit 15 GPLL0 -> GPU, bit 16 its divided tap; only ever ORed in, left set
#define GCC_CFG_AHB  0x00171004
#define GCC_GEMNOC   0x00171010
#define GCC_DDRSS    0x00171150
#define GPUCC        0x03D90000
#define PLL_MODE     (GPUCC + 0x00)
#define PLL_OPMODE   (GPUCC + 0x04)
#define PLL_L        (GPUCC + 0x10)
#define PLL_ALPHA    (GPUCC + 0x14)
#define PLL_USER     (GPUCC + 0x18)
#define PLL_USER_U   (GPUCC + 0x1C)
#define PLL_CFG      (GPUCC + 0x20)
#define PLL_CFG_U    (GPUCC + 0x24)
#define PLL_CFG_U1   (GPUCC + 0x28)
#define PLL_TEST     (GPUCC + 0x2C)
#define PLL_TEST_U   (GPUCC + 0x30)
#define CX_GDSCR     (GPUCC + 0x9080)
#define CX_HWCTRL    (GPUCC + 0x9094)
#define GMU_RCG      (GPUCC + 0x9318)
#define HUB_RCG      (GPUCC + 0x93EC)
#define GX_GDSCR     0x03D68024
#define GMU_AO_LO    0x03D7E100     // word 0x1f840

#define B(n) (1u << (n))
#define RCG_MASK 0x71Fu

static HANDLE gKey;
static BOOLEAN gQuick;              // no disk write at every step (stage 12)
static ULONG gRec[512], gRecN;
static BOOLEAN gBad;                // an access outside the windows was attempted

static volatile ULONG *Reg(ULONG pa, BOOLEAN write)
{
    for (ULONG i = 0; i < ARRAYSIZE(gWin); i++) {
        if (pa >= gWin[i].base && pa - gWin[i].base < gWin[i].size && !(pa & 3) && gWin[i].va
            && (!write || gStage >= gWin[i].wfrom))
            return (volatile ULONG *)(gWin[i].va + (pa - gWin[i].base));
    }
    gBad = TRUE;
    return NULL;
}

// Every register access is noted before it happens (value all ones) and filled in after it: an access that never comes back
// is the last one in the black box. The same register read again and again keeps one entry.
static volatile LONG gBbN;
static volatile ULONG *BbReg(ULONG pa, ULONG v)
{
    static ULONG last;
    volatile ULONG *e;
    if (!gBb) return NULL;
    if (pa != last) { InterlockedIncrement(&gBbN); last = pa; }
    e = gBb + 64 + 4 * ((ULONG)gBbN & (BB_RING - 1));
    e[1] = v; e[2] = BbUs(); e[3] = KeGetCurrentProcessorNumberEx(NULL); e[0] = pa;
    gBb[1] = (ULONG)gBbN;
    __dsb(_ARM64_BARRIER_SY);
    return e;
}
static ULONG Rd(ULONG pa)
{
    volatile ULONG *p = Reg(pa, FALSE), *e = BbReg(pa, 0xFFFFFFFF);
    ULONG v = p ? *p : 0xDEAD0000;
    __dsb(_ARM64_BARRIER_SY);
    if (e) e[1] = v;
    return v;
}

static void Wr(ULONG pa, ULONG v)
{
    volatile ULONG *p = Reg(pa, TRUE);
    BbReg(pa | 1, v);
    __dsb(_ARM64_BARRIER_SY);
    if (p) *p = v;
    __dsb(_ARM64_BARRIER_SY);
}

static ULONG Log(ULONG pa)
{
    ULONG v = Rd(pa);
    if (gRecN + 2 <= ARRAYSIZE(gRec)) { gRec[gRecN++] = pa; gRec[gRecN++] = v; }
    return v;
}

static NTSTATUS Set(PCWSTR n, ULONG type, void *data, ULONG len)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, n);
    return ZwSetValueKey(gKey, &s, 0, type, data, len);
}

static void SetDw(PCWSTR n, ULONG v) { Set(n, REG_DWORD, &v, 4); }

static ULONG GetDw(PCWSTR n, ULONG def)
{
    UNICODE_STRING s;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len;
    RtlInitUnicodeString(&s, n);
    if (!NT_SUCCESS(ZwQueryValueKey(gKey, &s, KeyValuePartialInformation, k, sizeof(buf), &len)) ||
        k->Type != REG_DWORD || k->DataLength != 4)
        return def;
    return *(ULONG *)k->Data;
}

// Progress survives a dead chip: what is on disk is the step that was about to start.
static BOOLEAN Mark(ULONG step)
{
    ULONG v = step;
    BbSet(2, step); BbSet(3, BbUs());
    return NT_SUCCESS(Set(L"Mark", REG_DWORD, &v, 4)) && (gQuick || NT_SUCCESS(ZwFlushKey(gKey)));
}

static BOOLEAN WaitBits(ULONG pa, ULONG mask, ULONG want, ULONG us)
{
    for (ULONG t = 0; t < us; t += 10) {
        if ((Rd(pa) & mask) == want) return TRUE;
        KeStallExecutionProcessor(10);
    }
    return (Rd(pa) & mask) == want;
}

// ---- power up / down ------------------------------------------------------------------------------------------------

// must: the step fails if the branch does not report running
static const struct { ULONG reg; BOOLEAN must; } gClk[] = {
    { GPUCC + 0x90BC, FALSE },  // gpu_cc_ahb_clk
    { GPUCC + 0x90E4, TRUE },   // gpu_cc_cxo_clk
    { GPUCC + 0x93E8, TRUE },   // gpu_cc_hub_aon_clk
    { GPUCC + 0x90E8, TRUE },   // gpu_cc_hub_cx_int_clk
    { GPUCC + 0x90D4, TRUE },   // gpu_cc_cx_gmu_clk
    { GPUCC + 0x90F4, FALSE },  // gpu_cc_memnoc_gfx_clk
    { GPUCC + 0x7000, FALSE },  // gpu_cc_hlos1_vote_gpu_smmu_clk
};
static ULONG gClkWas[ARRAYSIZE(gClk)], gClkDone;        // branches switched so far, and how they were found
static ULONG gGmuCfg, gHubCfg, gGemWas, gDdrWas;
static BOOLEAN gBusOn, gCxOurs, gPllOurs, gRcgOurs;

static BOOLEAN RcgSet(ULONG rcg, ULONG cfg)
{
    Wr(rcg + 4, (Rd(rcg + 4) & ~RCG_MASK) | (cfg & RCG_MASK));
    Wr(rcg, Rd(rcg) | B(0));
    return WaitBits(rcg, B(0), 0, 5000);
}

static BOOLEAN BusVotes(void)
{
    if (!Mark(10)) return FALSE;
    gGemWas = Log(GCC_GEMNOC);
    gDdrWas = Log(GCC_DDRSS);
    Wr(GCC_VOTE, Rd(GCC_VOTE) | B(15) | B(16));
    gBusOn = TRUE;
    Wr(GCC_GEMNOC, gGemWas | B(0));
    Wr(GCC_DDRSS, gDdrWas | B(0));
    WaitBits(GCC_GEMNOC, B(31), 0, 2000);
    WaitBits(GCC_DDRSS, B(31), 0, 2000);
    Log(GCC_VOTE); Log(GCC_GEMNOC); Log(GCC_DDRSS);
    return TRUE;
}

static BOOLEAN CxOn(void)
{
    ULONG v;
    if (!Mark(20)) return FALSE;            // first GPUCC access
    v = Log(CX_GDSCR);
    Log(CX_HWCTRL);
    if (v & B(31)) return TRUE;             // found on: not ours, so it is left on
    if (!Mark(21)) return FALSE;
    gCxOurs = TRUE;
    Wr(CX_GDSCR, (v | B(11)) & ~B(0));      // keep flip-flop state, leave software collapse
    if (!WaitBits(CX_GDSCR, B(31), B(31), 10000)) { Log(CX_GDSCR); return FALSE; }
    KeStallExecutionProcessor(5);
    Log(CX_GDSCR);
    return TRUE;
}

static BOOLEAN ClocksOn(void)
{
    if (!Mark(30)) return FALSE;
    if (Log(GX_GDSCR) & B(31)) return FALSE;    // the 3D core already has power: somebody else's state, hands off
    Log(PLL_MODE); Log(PLL_OPMODE); Log(PLL_L); Log(PLL_USER);
    gGmuCfg = Log(GMU_RCG + 4);
    gHubCfg = Log(HUB_RCG + 4);

    if (!((Rd(PLL_OPMODE) & 1) && (Rd(PLL_MODE) & B(0)))) {
        if (!Mark(31)) return FALSE;
        gPllOurs = TRUE;
        Wr(PLL_L, 0x34 | (0x44 << 16));     // 19.2 MHz * (0x34 + 0x1555/65536) = 1000 MHz
        Wr(PLL_ALPHA, 0x1555);
        Wr(PLL_CFG, 0x19660387);
        Wr(PLL_CFG_U, 0x098060A0);
        Wr(PLL_CFG_U1, 0xB416CB20);
        Wr(PLL_USER, 0x00000400);
        Wr(PLL_USER_U, 0x00000002);
        Wr(PLL_TEST, 0);
        Wr(PLL_TEST_U, 0);
        Wr(PLL_MODE, Rd(PLL_MODE) & ~B(0));
        Wr(PLL_OPMODE, 0);
        Wr(PLL_MODE, Rd(PLL_MODE) | B(2));
        Wr(PLL_OPMODE, 1);
        if (!WaitBits(PLL_MODE, B(31), B(31), 10000)) { Log(PLL_MODE); return FALSE; }
        Wr(PLL_USER, Rd(PLL_USER) | 7);
        Wr(PLL_MODE, Rd(PLL_MODE) | B(0));
    }
    Log(PLL_MODE); Log(PLL_USER);

    if (!Mark(32)) return FALSE;
    gRcgOurs = TRUE;
    if (!RcgSet(GMU_RCG, (2 << 8) | 1)) { Log(GMU_RCG); return FALSE; }     // PLL0 even, 500 MHz
    if (!RcgSet(HUB_RCG, (5 << 8) | 5)) { Log(HUB_RCG); return FALSE; }     // GPLL0 / 3, 200 MHz

    if (!Mark(33)) return FALSE;
    for (ULONG i = 0; i < ARRAYSIZE(gClk); i++) {
        gClkWas[i] = Log(gClk[i].reg);
        gClkDone = i + 1;
        Wr(gClk[i].reg, gClkWas[i] | B(0));
        if (!WaitBits(gClk[i].reg, B(31), 0, 2000) && gClk[i].must) { Log(gClk[i].reg); return FALSE; }
        Log(gClk[i].reg);
    }
    return TRUE;
}

static BOOLEAN Counter(void)
{
    LARGE_INTEGER f, t0, t1;
    ULONG a, b;
    if (!Mark(40)) return FALSE;            // first access to the GMU itself
    Log(GMU_AO_LO);
    a = Rd(GMU_AO_LO);
    t0 = KeQueryPerformanceCounter(&f);
    for (ULONG i = 0; i < 200; i++) KeStallExecutionProcessor(50);
    b = Rd(GMU_AO_LO);
    t1 = KeQueryPerformanceCounter(NULL);
    Log(GMU_AO_LO);
    if (t1.QuadPart <= t0.QuadPart) return FALSE;
    a = (ULONG)(((ULONGLONG)(b - a) * (ULONGLONG)f.QuadPart) / (ULONGLONG)(t1.QuadPart - t0.QuadPart));
    SetDw(L"Hz", a);
    return a > 19000000 && a < 19400000;
}

// Undoes exactly what was switched, newest first. Runs after success and after every failure.
static BOOLEAN Undo(void)
{
    BOOLEAN ok = TRUE;
    if (gRcgOurs) {                         // sources back while their branches still run
        ok &= RcgSet(GMU_RCG, gGmuCfg);
        ok &= RcgSet(HUB_RCG, gHubCfg);
    }
    while (gClkDone) {
        ULONG i = --gClkDone;
        if (!(gClkWas[i] & B(0))) Wr(gClk[i].reg, Rd(gClk[i].reg) & ~B(0));
    }
    if (gPllOurs) {
        Wr(PLL_MODE, Rd(PLL_MODE) & ~B(0));
        Wr(PLL_USER, Rd(PLL_USER) & ~7u);
        Wr(PLL_OPMODE, 0);
        KeStallExecutionProcessor(5);
        Log(PLL_MODE);
    }
    if (gCxOurs) {
        Wr(CX_GDSCR, Rd(CX_GDSCR) | B(0));
        ok &= WaitBits(CX_GDSCR, B(31), 0, 10000);
        Log(CX_GDSCR); Log(CX_HWCTRL);
    }
    if (gBusOn) {                           // GPLL0 votes stay; the two bus clocks go back
        if (!(gGemWas & B(0))) Wr(GCC_GEMNOC, Rd(GCC_GEMNOC) & ~B(0));
        if (!(gDdrWas & B(0))) Wr(GCC_DDRSS, Rd(GCC_DDRSS) & ~B(0));
        Log(GCC_GEMNOC); Log(GCC_DDRSS);
    }
    return ok;
}

// ---- SMMU and GMU memory (stages 4 and 5) ----------------------------------------------------------------------------

#define SMMU         0x03DA0000
#define S_CR0        (SMMU + 0x00)
#define S_IDR0       (SMMU + 0x20)
#define S_IDR1       (SMMU + 0x24)
#define S_GFSR       (SMMU + 0x48)
#define S_SMR(n)     (SMMU + 0x800 + 4 * (n))
#define S_S2CR(n)    (SMMU + 0xC00 + 4 * (n))
#define S_CBAR(n)    (SMMU + 0x1000 + 4 * (n))
#define S_CBA2R(n)   (SMMU + 0x1800 + 4 * (n))
#define S_CB(n, r)   (SMMU + (32 + (n)) * 0x1000 + (r))     // IDR1 0x40000015: 32 pages before the contexts, checked below
#define CB_SCTLR     0x00
#define CB_ACTLR     0x04
#define CB_TCR2      0x10
#define S_PRR_LOW    (SMMU + 0x6008)         // address of the "empty" page (sparse.inc)
#define S_PRR_HIGH   (SMMU + 0x600C)
#define CB_TTBR0     0x20
#define CB_TTBR1     0x28
#define CB_TCR       0x30
#define CB_MAIR0     0x38
#define CB_MAIR1     0x3C
#define CB_FSR       0x58
#define CB_FAR       0x60
#define CB_FSYNR0    0x68
#define CB_TLBIASID  0x610
#define CB_TLBSYNC   0x7F0
#define CB_TLBSTATUS 0x7F4
#define FSR_ALL      0xC00001FE

#define GMU_CTX      1              // context bank and stream entry 1, stream 5 (device tree)
#define GMU_SID      5
#define GMU_RESET    0x03D7E000     // word 0x1f800, bit 0 holds the GMU's processor in reset
#define GMU_ITCM     0x03D6D000     // word 0x1b400
#define GMU_DTCM     0x03D71000     // word 0x1c400

#define FW_SIZE      88896
#define FW_FNV       0x54C07965ABC182C7ULL
#define RAM_LOW      0x8C0000000LL
#define RAM_HIGH     0xAAFFFFFFFLL
#define ICACHE_VA    0x00004000u
#define ICACHE_SIZE  0x00FFC000u
#define SMALL_TABLES 0x10000u       // page tables: at most 16
#define SMALL_SIZE   (SMALL_TABLES + 0x4000 + 0x4000 + 0x4000 + 0x7000)

static UCHAR *gFw;
static PMDL gIcMdl;
static UCHAR *gIc, *gSmall;         // non-cached views
static UCHAR *gCore, *gZap;         // the 3D core's block (non-cached, in one piece), the ZAP file
static ULONGLONG gCorePa;
static ULONGLONG gSmallPa;
static ULONG gTables;
static BOOLEAN gSmmuTouched, gCoreSmmu;

// GMU address -> place in the small block. Dummy, log, HFI, debug (Linux a8xx layout).
static const struct { ULONG va, size, off; } gSmallMap[] = {
    { 0x60000000, 0x4000, SMALL_TABLES },
    { 0x60004000, 0x4000, SMALL_TABLES + 0x4000 },
    { 0x60008000, 0x4000, SMALL_TABLES + 0x8000 },
    { 0x60400000, 0x7000, SMALL_TABLES + 0xC000 },
};

static void CleanInvalidate(PVOID p, SIZE_T n)
{
    for (ULONG_PTR a = (ULONG_PTR)p & ~63ULL; a < (ULONG_PTR)p + n; a += 64)
        __asm__ volatile("dc civac, %0" : : "r"(a));
    __dsb(_ARM64_BARRIER_SY);
}

// Reads a file of exactly this size and checksum: the ones iOS and Android use on this phone
static UCHAR *FileLoad(PCWSTR name, ULONG size, ULONGLONG fnv)
{
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE h;
    LARGE_INTEGER off = { 0 };
    ULONGLONG f = 0xCBF29CE484222325ULL;
    NTSTATUS st;
    UCHAR *p = ExAllocatePool2(POOL_FLAG_NON_PAGED, size + 16, 'gPxN');
    if (!p) return NULL;
    RtlInitUnicodeString(&n, name);
    InitializeObjectAttributes(&oa, &n, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    st = ZwCreateFile(&h, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, 0, FILE_SHARE_READ, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (NT_SUCCESS(st)) {
        st = ZwReadFile(h, NULL, NULL, NULL, &io, p, size + 16, &off, NULL);
        ZwClose(h);
        if (NT_SUCCESS(st) && io.Information == size) {
            for (ULONG i = 0; i < size; i++) f = (f ^ p[i]) * 0x100000001B3ULL;
            if (f == fnv) return p;
        }
    }
    ExFreePoolWithTag(p, 'gPxN');
    return NULL;
}

static BOOLEAN FwLoad(void)
{
    gFw = FileLoad(L"\\??\\C:\\peach-stage1\\gpufw\\gen80000_gmu.bin", FW_SIZE, FW_FNV);
    return gFw != NULL;
}

// RAM the GPU may use: what Android (live/iomem.txt) has as "System RAM" without a "reserved" inside, since there the GPU gets any such page.
// Windows also hands out pages from areas Android reserves; those are left out. Registry Wide=0: only the range of the first starts.
static ULONG gWide = 1;
static BOOLEAN PaOk(ULONGLONG pa)
{
    if (pa & 0xFFF) return FALSE;
    if (pa >= RAM_LOW) return pa <= (gWide ? 0xAF0F35FFFULL : RAM_HIGH);
    return gWide && ((pa >= 0x885C00000 && pa < 0x8AF900000) || (pa >= 0x8B0000000 && pa < 0x8B72C0000) || (pa >= 0xB81C0000 && pa < 0xC3C00000) ||
           (pa >= 0xA2880000 && pa < 0xA9D20000) || (pa >= 0xAA140000 && pa < 0xAFFFE000) || (pa >= 0xB0000000 && pa < 0xB7136000));
}

static ULONGLONG *Table(ULONGLONG pa) { return (ULONGLONG *)(gSmall + (pa - gSmallPa)); }

static ULONGLONG *Next(ULONGLONG *entry)
{
    if (!(*entry & 1)) {
        if (gTables * 0x1000 >= SMALL_TABLES) return NULL;
        *entry = (gSmallPa + 0x1000ULL * gTables++) | 3;
    }
    return Table(*entry & 0xFFFFFFFFF000ULL);
}

// 4 KB pages, 39-bit space, three levels; normal non-cached, outer shareable, accessed, not global, privileged
static BOOLEAN MapPage(ULONG va, ULONGLONG pa)
{
    ULONGLONG *t = (ULONGLONG *)gSmall;
    if (!PaOk(pa)) return FALSE;
    if (!(t = Next(&t[va >> 30]))) return FALSE;
    if (!(t = Next(&t[(va >> 21) & 0x1FF]))) return FALSE;
    t[(va >> 12) & 0x1FF] = pa | (2ULL << 8) | (1ULL << 10) | (1ULL << 11) | 3;
    return TRUE;
}

static ULONGLONG Walk(ULONG va)             // the same walk the SMMU makes, from what is really in RAM
{
    ULONGLONG e = ((volatile ULONGLONG *)gSmall)[va >> 30];
    if ((e & 3) != 3) return 0;
    e = ((volatile ULONGLONG *)Table(e & 0xFFFFFFFFF000ULL))[(va >> 21) & 0x1FF];
    if ((e & 3) != 3) return 0;
    e = ((volatile ULONGLONG *)Table(e & 0xFFFFFFFFF000ULL))[(va >> 12) & 0x1FF];
    return (e & 3) == 3 ? e & 0xFFFFFFFFF000ULL : 0;
}

static UCHAR *RamAt(ULONG va, ULONG size)   // our view of a GMU address, NULL if it has no memory
{
    if (va >= ICACHE_VA && size <= ICACHE_SIZE && va - ICACHE_VA <= ICACHE_SIZE - size) return gIc + (va - ICACHE_VA);
    for (ULONG i = 0; i < ARRAYSIZE(gSmallMap); i++)
        if (va >= gSmallMap[i].va && size <= gSmallMap[i].size && va - gSmallMap[i].va <= gSmallMap[i].size - size)
            return gSmall + gSmallMap[i].off + (va - gSmallMap[i].va);
    return NULL;
}

typedef struct { ULONG addr, size, type, value; } FWBLK;
static ULONG gTcmWords, gRamBytes;

// op 0: RAM blocks written, 1: RAM blocks compared, 2: TCM blocks written, 3: TCM blocks compared. Returns mismatches.
static ULONG FwPass(ULONG op)
{
    ULONG bad = 0, at = 0, w, n = 0;
    while (at + sizeof(FWBLK) <= FW_SIZE) {
        FWBLK b;
        const UCHAR *p;
        ULONG tcm = 0;
        RtlCopyMemory(&b, gFw + at, sizeof(b));
        at += sizeof(b);
        if (b.size > FW_SIZE - at || (b.size & 3)) return 0xFFFF0001;
        p = gFw + at;
        at += b.size;
        if (!b.size) continue;
        if (b.addr < 0x4000 && b.size <= 0x4000 - b.addr) tcm = GMU_ITCM + b.addr;
        else if (b.addr - 0x10004000 < 0x4000 && b.size <= 0x4000 - (b.addr - 0x10004000)) tcm = GMU_DTCM + (b.addr - 0x10004000);
        if (tcm) {
            if (op < 2) continue;
            for (ULONG i = 0; i < b.size; i += 4) {
                RtlCopyMemory(&w, p + i, 4);
                if (op == 2) Wr(tcm + i, w); else if (Rd(tcm + i) != w) bad++;
                n++;
            }
            gTcmWords = n;
        } else {
            UCHAR *r = RamAt(b.addr, b.size);
            if (!r) return 0xFFFF0002;
            if (op == 0) { RtlCopyMemory(r, p, b.size); n += b.size; gRamBytes = n; }
            if (op == 1) for (ULONG i = 0; i < b.size; i++) if (((volatile UCHAR *)r)[i] != p[i]) bad++;
        }
    }
    __dsb(_ARM64_BARRIER_SY);
    return at == FW_SIZE ? bad : 0xFFFF0003;
}

static void MemFree(void)
{
    if (gIc) MmUnmapLockedPages(gIc, gIcMdl);
    if (gIcMdl) { MmFreePagesFromMdl(gIcMdl); ExFreePool(gIcMdl); }
    if (gSmall) MmFreeContiguousMemory(gSmall);
    if (gFw) ExFreePoolWithTag(gFw, 'gPxN');
    if (gCore) MmFreeContiguousMemory(gCore);
    if (gZap) ExFreePoolWithTag(gZap, 'gPxN');
    gIc = gSmall = gFw = gCore = gZap = NULL;
    gIcMdl = NULL;
}

static BOOLEAN MemPrepare(void)
{
    PHYSICAL_ADDRESS lo, hi, z, pa;
    PPFN_NUMBER pfn;
    ULONGLONG min = ~0ULL, max = 0;
    if (!FwLoad()) return FALSE;
    lo.QuadPart = RAM_LOW; hi.QuadPart = RAM_HIGH; z.QuadPart = 0;
    gSmall = MmAllocateContiguousNodeMemory(SMALL_SIZE, lo, hi, z, PAGE_READWRITE | PAGE_WRITECOMBINE, MM_ANY_NODE_OK);
    if (!gSmall) return FALSE;
    pa = MmGetPhysicalAddress(gSmall);
    gSmallPa = pa.QuadPart;
    Set(L"SmallPa", REG_BINARY, &gSmallPa, 8);
    if (!PaOk(gSmallPa) || !PaOk(gSmallPa + SMALL_SIZE - 0x1000)) return FALSE;
    gIcMdl = MmAllocatePagesForMdlEx(lo, hi, z, ICACHE_SIZE, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
    if (!gIcMdl || MmGetMdlByteCount(gIcMdl) != ICACHE_SIZE) return FALSE;
    gIc = MmMapLockedPagesSpecifyCache(gIcMdl, KernelMode, MmWriteCombined, NULL, FALSE,
                                       NormalPagePriority | MdlMappingNoExecute);
    if (!gIc) return FALSE;
    CleanInvalidate(gSmall, SMALL_SIZE);    // no old cache line may land on top of what is written below
    CleanInvalidate(gIc, ICACHE_SIZE);
    RtlZeroMemory(gSmall, SMALL_SIZE);
    RtlZeroMemory(gIc, ICACHE_SIZE);
    gTables = 1;                            // the root is the first page
    pfn = MmGetMdlPfnArray(gIcMdl);
    for (ULONG i = 0; i < ICACHE_SIZE / 0x1000; i++) {
        ULONGLONG p = (ULONGLONG)pfn[i] << 12;
        if (p < min) min = p;
        if (p > max) max = p;
        if (!MapPage(ICACHE_VA + i * 0x1000, p)) return FALSE;
    }
    Set(L"IcMinPa", REG_BINARY, &min, 8);
    Set(L"IcMaxPa", REG_BINARY, &max, 8);
    for (ULONG k = 0; k < ARRAYSIZE(gSmallMap); k++)
        for (ULONG o = 0; o < gSmallMap[k].size; o += 0x1000)
            if (!MapPage(gSmallMap[k].va + o, gSmallPa + gSmallMap[k].off + o)) return FALSE;
    __dsb(_ARM64_BARRIER_SY);
    for (ULONG i = 0; i < ICACHE_SIZE / 0x1000; i++)
        if (Walk(ICACHE_VA + i * 0x1000) != (ULONGLONG)pfn[i] << 12) return FALSE;
    for (ULONG k = 0; k < ARRAYSIZE(gSmallMap); k++)
        for (ULONG o = 0; o < gSmallMap[k].size; o += 0x1000)
            if (Walk(gSmallMap[k].va + o) != gSmallPa + gSmallMap[k].off + o) return FALSE;
    if (Walk(0) || Walk(0x3000) || Walk(0x01000000) || Walk(0x6000C000) || Walk(0x60407000)) return FALSE;
    SetDw(L"Tables", gTables);
    if (FwPass(0) || FwPass(1)) return FALSE;
    SetDw(L"RamBytes", gRamBytes);
    return TRUE;
}

// The 3D core's block: where each part lies in it and where the core sees it (addresses as in the iOS port)
#define C_TABLES     0x00000            // root, level 2, eight level 3 for 0x01000000..0x01FFFFFF
#define C_RING       0x10000
#define C_SCRATCH    0x18000
#define C_PWRUP      0x1C000
#define C_SQE        0x20000
#define C_AQE        0x3C000
#define C_META       0x44000            // ZAP header and hashes, for the secure world; not mapped for the core
#define C_SIZE       0x45000
static const struct { ULONG va, size, off, ro; } gCoreMap[] = {
    { 0x01000000, 0x8000, C_RING, 0 },
    { 0x01100000, (SQE_SIZE - 4 + 0xFFF) & ~0xFFFu, C_SQE, 1 },
    { 0x01200000, (AQE_SIZE - 4 + 0xFFF) & ~0xFFFu, C_AQE, 1 },
    { 0x01300000, 0x4000, C_SCRATCH, 0 },
    { 0x01400000, 0x4000, C_PWRUP, 0 },
};

static BOOLEAN CorePrepare(void)
{
    PHYSICAL_ADDRESS lo, hi, z;
    PPHYSICAL_MEMORY_RANGE ram;
    ULONGLONG *root, *l2, *l3;
    UCHAR *f;

    C_ASSERT(((SQE_SIZE - 4 + 0xFFF) & ~0xFFFu) <= C_AQE - C_SQE);
    C_ASSERT(((AQE_SIZE - 4 + 0xFFF) & ~0xFFFu) <= C_META - C_AQE);
    ram = MmGetPhysicalMemoryRanges();      // the ZAP place must not be memory Windows uses
    if (!ram) return FALSE;
    for (ULONG i = 0; ram[i].BaseAddress.QuadPart || ram[i].NumberOfBytes.QuadPart; i++) {
        if (ram[i].BaseAddress.QuadPart < 0x9B09C000LL &&
            ram[i].BaseAddress.QuadPart + ram[i].NumberOfBytes.QuadPart > 0x9B09A000LL) { ExFreePool(ram); return FALSE; }
    }
    ExFreePool(ram);

    lo.QuadPart = RAM_LOW; hi.QuadPart = RAM_HIGH; z.QuadPart = 0;
    gCore = MmAllocateContiguousNodeMemory(C_SIZE, lo, hi, z, PAGE_READWRITE | PAGE_WRITECOMBINE, MM_ANY_NODE_OK);
    if (!gCore) return FALSE;
    gCorePa = MmGetPhysicalAddress(gCore).QuadPart;
    if (!PaOk(gCorePa) || !PaOk(gCorePa + C_SIZE - 0x1000)) return FALSE;
    CleanInvalidate(gCore, C_SIZE);
    RtlZeroMemory(gCore, C_SIZE);
    root = (ULONGLONG *)gCore; l2 = root + 512; l3 = l2 + 512;
    root[0] = (gCorePa + 0x1000) | 3;
    for (ULONG i = 0; i < 8; i++) l2[8 + i] = (gCorePa + 0x2000 + 0x1000 * i) | 3;
    for (ULONG k = 0; k < ARRAYSIZE(gCoreMap); k++)
        for (ULONG o = 0; o < gCoreMap[k].size; o += 0x1000)    // non-cached, shared, privileged accesses only
            l3[(gCoreMap[k].va + o - 0x01000000) >> 12] = (gCorePa + gCoreMap[k].off + o) |
                (gCoreMap[k].ro ? 1ULL << 7 : 0) | (2ULL << 8) | (1ULL << 10) | (1ULL << 11) | 3;

    if (!(f = FileLoad(L"\\??\\C:\\peach-stage1\\gpufw\\gen80000_sqe.fw", SQE_SIZE, SQE_FNV))) return FALSE;
    RtlCopyMemory(gCore + C_SQE, f + 4, SQE_SIZE - 4);          // past the first word, as Linux does
    ExFreePoolWithTag(f, 'gPxN');
    if (!(f = FileLoad(L"\\??\\C:\\peach-stage1\\gpufw\\gen80000_aqe.fw", AQE_SIZE, AQE_FNV))) return FALSE;
    RtlCopyMemory(gCore + C_AQE, f + 4, AQE_SIZE - 4);
    ExFreePoolWithTag(f, 'gPxN');
    if (!(gZap = FileLoad(L"\\??\\C:\\peach-stage1\\gpufw\\gen80000_zap.mbn", ZAP_SIZE, ZAP_FNV))) return FALSE;
    RtlCopyMemory(gCore + C_META, gZap, 0x94);                  // ELF header and program headers
    RtlCopyMemory(gCore + C_META + 0x94, gZap + 0x2000, 0xF38); // hash segment
    __dsb(_ARM64_BARRIER_SY);
    return TRUE;
}

static BOOLEAN SmmuLook(void)
{
    if (!Mark(50)) return FALSE;            // first access to the GPU SMMU
    ULONG id1 = Log(S_IDR1);
    if (id1 != 0x40000015) return FALSE;    // not the layout this driver knows
    Log(S_IDR0); Log(S_CR0); Log(S_GFSR);
    for (ULONG i = 0; i < 4; i++) { Log(S_SMR(i)); Log(S_S2CR(i)); Log(S_CBAR(i)); Log(S_CB(i, CB_SCTLR)); }
    return TRUE;
}

static ULONG GmuMemory(void)
{
    ULONGLONG root = gSmallPa | ((ULONGLONG)GMU_CTX << 48);
    ULONG bad;

    // Context registers hold random bits after power-up, so "in use" is judged by the stream entries (IDR0: 24 of them).
    for (ULONG i = 0; i < (Rd(S_IDR0) & 0xFF); i++)
        if (Rd(S_SMR(i)) & B(31)) return 61;
    if (!Mark(62)) return 62;
    Log(GMU_RESET);
    Wr(GMU_RESET, 1);
    if (!(Log(GMU_RESET) & 1)) return 62;   // the processor must stay in reset for all of this stage
    if (!Mark(63)) return 63;
    bad = FwPass(2);
    if (!bad) bad = FwPass(3);
    SetDw(L"TcmWords", gTcmWords);
    SetDw(L"TcmBad", bad);
    if (bad) return 63;

    if (!Mark(64)) return 64;               // first SMMU write
    gSmmuTouched = TRUE;
    Wr(S_CB(GMU_CTX, CB_SCTLR), 0);
    Wr(S_CBA2R(GMU_CTX), 1);                // 64-bit descriptors
    Wr(S_CBAR(GMU_CTX), (1u << 16) | (3u << 8) | (0xFu << 12));
    Wr(S_CB(GMU_CTX, CB_TCR2), 1u | (1u << 4) | (7u << 15));                            // 36-bit output, 16-bit ASID
    Wr(S_CB(GMU_CTX, CB_TCR), 25u | (1u << 8) | (1u << 10) | (3u << 12) | (1u << 23));  // 39 bits, TTBR1 off
    Wr(S_CB(GMU_CTX, CB_TTBR0), (ULONG)root);
    Wr(S_CB(GMU_CTX, CB_TTBR0 + 4), (ULONG)(root >> 32));
    Wr(S_CB(GMU_CTX, CB_TTBR1), 0);
    Wr(S_CB(GMU_CTX, CB_TTBR1 + 4), 0);
    Wr(S_CB(GMU_CTX, CB_MAIR0), 0xF404FF44);
    Wr(S_CB(GMU_CTX, CB_MAIR1), 0);
    Wr(S_CB(GMU_CTX, CB_FSR), FSR_ALL);
    Wr(S_CB(GMU_CTX, CB_TLBIASID), GMU_CTX);
    Wr(S_CB(GMU_CTX, CB_TLBSYNC), 1);
    if (!WaitBits(S_CB(GMU_CTX, CB_TLBSTATUS), 1, 0, 100000)) return 64;
    if (!Mark(65)) return 65;
    Wr(S_CB(GMU_CTX, CB_SCTLR), 0x1027);    // on, access flag, faults reported, ASID-tagged
    Wr(S_S2CR(GMU_CTX), GMU_CTX);
    Wr(S_SMR(GMU_CTX), B(31) | GMU_SID);
    KeStallExecutionProcessor(1000);
    Log(S_CBA2R(GMU_CTX)); Log(S_CBAR(GMU_CTX)); Log(S_CB(GMU_CTX, CB_TCR2)); Log(S_CB(GMU_CTX, CB_TCR));
    Log(S_CB(GMU_CTX, CB_TTBR0 + 4)); Log(S_CB(GMU_CTX, CB_MAIR0)); Log(S_CB(GMU_CTX, CB_FSYNR0));
    if (Log(S_SMR(GMU_CTX)) != (B(31) | GMU_SID)) return 65;
    if ((Log(S_S2CR(GMU_CTX)) & 0x300FF) != GMU_CTX) return 65;
    if (!(Log(S_CB(GMU_CTX, CB_SCTLR)) & 1)) return 65;
    if (Log(S_CB(GMU_CTX, CB_TTBR0)) != (ULONG)root) return 65;
    if (Log(S_CB(GMU_CTX, CB_FSR)) & FSR_ALL) return 66;
    Log(S_GFSR);
    if (!(Rd(GMU_RESET) & 1)) return 67;
    if (FwPass(1)) return 68;               // nothing wrote over the firmware in RAM
    return 0;
}

// TRUE only if it reads back that nothing of ours is reachable through the SMMU any more.
static BOOLEAN SmmuOff(void)
{
    BOOLEAN ok = TRUE;
    if (!gSmmuTouched) return TRUE;
    if (!(Rd(GMU_RESET) & 1)) { Wr(GMU_RESET, 1); ok = FALSE; }
    Wr(S_SMR(GMU_CTX), 0);
    Wr(S_S2CR(GMU_CTX), 2u << 16);          // fault
    Wr(S_CB(GMU_CTX, CB_SCTLR), 0);
    Wr(S_CB(GMU_CTX, CB_TLBIASID), GMU_CTX);
    Wr(S_CB(GMU_CTX, CB_TLBSYNC), 1);
    ok &= WaitBits(S_CB(GMU_CTX, CB_TLBSTATUS), 1, 0, 100000);
    if (gCoreSmmu) {
        Wr(S_SMR(0), 0); Wr(S_SMR(2), 0);
        Wr(S_S2CR(0), 2u << 16); Wr(S_S2CR(2), 2u << 16);
        Wr(S_CB(0, CB_SCTLR), 0);
        Wr(S_CB(0, CB_TLBIASID), 0);
        Wr(S_CB(0, CB_TLBSYNC), 1);
        ok &= WaitBits(S_CB(0, CB_TLBSTATUS), 1, 0, 100000);
        ok &= !((Log(S_SMR(0)) | Log(S_SMR(2))) & B(31)) && !(Rd(S_CB(0, CB_SCTLR)) & 1);
    }
    ok &= !(Log(S_SMR(GMU_CTX)) & B(31));
    ok &= !(Log(S_CB(GMU_CTX, CB_SCTLR)) & 1);
    ok &= (Log(GMU_RESET) & 1) != 0;
    return ok;
}

// ---- GMU start and stop (stage 6) ------------------------------------------------------------------------------------

#define GPUR(w)          (0x03D00000 + 4 * (w))
#define GBIF_CX_CONFIG   GPUR(0x03C00)
#define GBIF_QSB(i)      GPUR(0x03C03 + (i))
#define GBIF_HALT        GPUR(0x03C45)
#define GBIF_HALT_ACK    GPUR(0x03C46)
#define GMU_FW_VERSION   GPUR(0x1D3F8)
#define GMU_ICACHE_CFG   GPUR(0x1F400)
#define GMU_DCACHE_CFG   GPUR(0x1F401)
#define GMU_SYSBUS_CFG   GPUR(0x1F40F)
#define GMU_QOS_CTRL     GPUR(0x1F50B)
#define GMU_PWR_STATUS   GPUR(0x1F7E8)
#define GMU_RPMH_STATE   GPUR(0x1F7E9)
#define GMU_FAL_INTF     GPUR(0x1F7EC)
#define GMU_FALNEXT_INTF GPUR(0x1F7ED)
#define GMU_BOOT_CONFIG  GPUR(0x1F801)
#define GMU_INIT_RESULT  GPUR(0x1F81C)
#define GMU_CM3_CFG      GPUR(0x1F82D)
#define HFI_STATUS       GPUR(0x1F980)
#define HFI_QTBL_INFO    GPUR(0x1F984)
#define HFI_QTBL_ADDR    GPUR(0x1F985)
#define HFI_CTRL_INIT    GPUR(0x1F986)
#define G2H_CLR          GPUR(0x1F991)
#define G2H_INFO         GPUR(0x1F992)
#define G2H_MASK         GPUR(0x1F993)
#define GMU_GENERAL(n)   GPUR(0x1F9C0 + (n))
#define AO_INT_CLR       GPUR(0x23B04)
#define AO_INT_STATUS    GPUR(0x23B05)
#define AO_INT_MASK      GPUR(0x23B06)
#define RSCC_REQ         GPUR(0x23B07)
#define RSCC_ACK         GPUR(0x23B08)
#define AO_CX_BUSY       GPUR(0x23B0C)
#define FENCE_CTRL       GPUR(0x23B10)
#define FENCE_RANGE0     GPUR(0x23B11)
#define FENCE_STAT_CLR   GPUR(0x23B14)
#define RSCC(w)          (0x03D50000 + 4 * (w))
#define RSCC_STATUS0     RSCC(0x004)        // bit 16: asleep
#define RSCC_SEQ_BUSY    RSCC(0x101)
#define RSCC_TCS(n)      RSCC(0x34A + 0xA8 * (n))   // bit 0: idle

#define HFI_VA           0x60008000u
#define LOG_VA           0x60004000u

static BOOLEAN gGmuTouched, gGmuRan;

// One secure call, resumed while it reports "interrupted" (1) with the session in x6, as Linux does. Bounded.
static ULONGLONG gScm4;                   // fourth argument, for the one call that has one
static LONG ScmOnce(ULONGLONG fn, ULONGLONG info, ULONGLONG a, ULONGLONG b, ULONGLONG c, ULONGLONG out[3])
{
    ULONGLONG id = fn, sess = 0;
    for (ULONG n = 0; n < 1000000; n++) {
        register ULONGLONG x0 __asm__("x0") = id;
        register ULONGLONG x1 __asm__("x1") = info;
        register ULONGLONG x2 __asm__("x2") = a;
        register ULONGLONG x3 __asm__("x3") = b;
        register ULONGLONG x4 __asm__("x4") = c;
        register ULONGLONG x5 __asm__("x5") = gScm4;
        register ULONGLONG x6 __asm__("x6") = sess;
        register ULONGLONG x7 __asm__("x7") = 0;
        __asm__ volatile("smc #0"
                         : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
                         :
                         : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory", "cc");
        if (x0 != 1) { out[0] = x1; out[1] = x2; out[2] = x3; return (LONG)x0; }
        id = 1;
        sess = x6;
    }
    out[0] = ~0ULL; out[1] = out[2] = 0;
    return -1000;
}

// ... and waited for while the secure world puts it to sleep (2) or is busy (-12)
static LONG Scm3(ULONGLONG fn, ULONGLONG info, ULONGLONG a, ULONGLONG b, ULONGLONG c, ULONGLONG *ans)
{
    ULONGLONG o[3], w[3];
    LONG rc = 0;
    for (ULONG busy = 0; busy < 20; busy++) {
        rc = ScmOnce(fn, info, a, b, c, o);
        for (ULONG s = 0; rc == 2 && s < 64; s++) {
            ULONG ctx = (ULONG)o[0], call = (ULONG)o[1];
            for (ULONG p = 0; p < 1000; p++) {
                if (ScmOnce(0xC2002403ULL, 0, 0, 0, 0, w) == 0 && (ULONG)w[0] == ctx) break;
                KeStallExecutionProcessor(2000);
            }
            rc = ScmOnce(0x42002402ULL, 1, call, 0, 0, o);
        }
        if (rc != -12) break;
        KeStallExecutionProcessor(30000);
    }
    *ans = o[0];
    return rc;
}

static LONG Scm(ULONGLONG fn, ULONGLONG info, ULONGLONG a, ULONGLONG b, ULONGLONG *ans) { return Scm3(fn, info, a, b, 0, ans); }

static void HfiPrepare(void)
{
    volatile ULONG *t = (volatile ULONG *)RamAt(HFI_VA, 0x4000);
    t[0] = 0;                               // version
    t[1] = 24 + 3 * 48;                     // bytes: table header + three queue headers
    t[2] = 24 / 4;                          // first queue header, in words
    t[3] = 48 / 4;                          // queue header size, in words
    t[4] = 3; t[5] = 3;                     // queues, active queues
    for (ULONG i = 0; i < 3; i++) {         // 0 to the GMU, 1 answers, 2 debug
        volatile ULONG *q = t + 6 + 12 * i;
        q[0] = 1;                           // enabled
        q[1] = HFI_VA + 0x1000 * (i + 1);
        q[2] = (10u << 8) | i;
        q[3] = 1024;                        // words
        q[4] = 0; q[5] = 0;
        q[6] = 1; q[7] = 1; q[8] = 1; q[9] = 0;
        q[10] = 0; q[11] = 0;               // read, write index
    }
    __dsb(_ARM64_BARRIER_SY);
}

static ULONG GmuStart(void)
{
    ULONGLONG ans = 0;
    ULONG ver, r;
    LONG sc;

    HfiPrepare();
    if (!Mark(70)) return 70;
    Log(RSCC_STATUS0); Log(RSCC_SEQ_BUSY); Log(AO_CX_BUSY); Log(GBIF_HALT); Log(GBIF_HALT_ACK);

    if (!Mark(71)) return 71;               // secure world: GPU always-on and temperature registers (needs CX on)
    sc = Scm(0x42002801ULL, 1, B(0) | B(1) | B(3), 0, &ans);
    SetDw(L"Scm", (ULONG)sc);
    if (sc) return 71;

    if (!Mark(72)) return 72;
    gGmuTouched = TRUE;
    Wr(AO_INT_CLR, 0xFFFFFFFF); Wr(AO_INT_MASK, 0xFFFFFFFF);
    Wr(G2H_CLR, 0xFFFFFFFF);    Wr(G2H_MASK, 0xFFFFFFFF);
    Wr(GMU_FALNEXT_INTF, 1);
    Wr(GMU_FAL_INTF, 1);
    if (Rd(RSCC_STATUS0) & B(16)) {         // its RPMh channel sleeps: wake it
        Wr(RSCC_REQ, B(1));
        if (!WaitBits(RSCC_ACK, B(1), B(1), 100000) || !WaitBits(RSCC_SEQ_BUSY, ~0u, 0, 100000)) {
            Log(RSCC_ACK); Log(RSCC_SEQ_BUSY);
            Wr(RSCC_REQ, 0);
            return 72;
        }
        Wr(RSCC_REQ, 0);
    }
    Log(RSCC_STATUS0);
    Wr(GMU_INIT_RESULT, 0);
    Wr(GMU_BOOT_CONFIG, 2);
    Wr(HFI_QTBL_ADDR, HFI_VA);
    Wr(HFI_QTBL_INFO, 1);
    Wr(FENCE_RANGE0, B(31) | (0x32u << 18) | 0x8C0);
    Wr(GMU_CM3_CFG, 0x4052);
    Wr(GMU_GENERAL(10), 0x08000100);        // this GPU's id as the firmware expects it
    Wr(GMU_GENERAL(8), LOG_VA | (0x4000 / 0x1000 - 1));
    for (ULONG i = 0; i < 4; i++) Wr(GBIF_QSB(i), 0x00071E20);
    Wr(GBIF_CX_CONFIG, 0x20023000);
    Wr(GMU_QOS_CTRL, 0x33);
    Wr(GMU_SYSBUS_CFG, 1);
    Wr(GMU_ICACHE_CFG, 1);
    Wr(GMU_DCACHE_CFG, 1);
    ver = Log(GMU_FW_VERSION);
    if (ver <= 0x20010004) return 73;       // older protocol, not this file
    Wr(GMU_GENERAL(9), 0);
    if (!(Rd(GMU_RESET) & 1)) return 73;

    if (!Mark(74)) return 74;               // the GMU runs from here on
    gGmuRan = TRUE;
    Wr(GMU_RESET, 0);
    WaitBits(GMU_INIT_RESULT, 0x1FF, 0x100, 100000);
    r = Log(GMU_INIT_RESULT);
    SetDw(L"InitResult", r);
    if ((r & 0x1FF) != 0x100) return 74;

    if (!Mark(75)) return 75;
    Wr(HFI_CTRL_INIT, 1);
    WaitBits(HFI_STATUS, 1, 1, 1000000);
    r = Log(HFI_STATUS);
    SetDw(L"HfiStatus", r);
    if (!(r & 1)) return 75;
    KeStallExecutionProcessor(1000);
    if (Log(S_CB(GMU_CTX, CB_FSR)) & FSR_ALL) return 76;
    return 0;
}

// ---- tables, 3D core power (stages 7 and 8) ---------------------------------------------------------------------------

#define H2G_SET          GPUR(0x1F994)
#define RBBM_STATUS      GPUR(0x00012)      // 3D core: a read without its power hangs the bus
#define RBBM_INT_STATUS  GPUR(0x0006A)
#define CP_RB_BASE       GPUR(0x00800)
#define TEMP_START       1100               // 0.1 C: no start from here up
#define TEMP_STOP        1200               // power off at once; at 125 C the firmware resets the phone
#define START_SPEED      1                  // 160 MHz
#define START_BUS        4                  // kBusOf[START_SPEED]; lower ones make the phone reset, see gen_tables.py
#define PWRC_ENABLE      GPUR(0x1FC10)
#define PWRC_SEL0        GPUR(0x1FC40)
#define PWRC_LO0         GPUR(0x1FCA0)      // 19.2 MHz ticks the 3D core was busy
#define CX_BUSY_MASK     GPUR(0x23B0E)
static ULONG gSpeed = START_SPEED;          // index in the tables

static BOOLEAN gHfiUp, gCoreAsked;
static BOOLEAN gCoreRuns, gCoreHung, gCoreLost, gZapOn, gZapTried;
static ULONG gSeq, gAns[24], gAnsN;         // per message: id, result, microseconds

// Hottest of the GPU's eight sensors in 0.1 C, or 9999 if fewer than "need" are valid
static LONG GpuTemp(ULONG need)
{
    LONG max = -9999;
    ULONG n = 0;
    for (ULONG i = 1; i <= 8; i++) {
        for (ULONG k = 0; k < 3; k++) {
            ULONG v = Rd(0x0C22A0A0 + 4 * i);
            LONG t = (LONG)(v << 20) >> 20;
            if (!(v & B(21))) continue;
            if (t > max) max = t;
            n++;
            break;
        }
    }
    return n < need ? 9999 : max;
}

// Everything waiting in a queue from the GMU. TRUE if the answer to hdr was there.
static BOOLEAN HfiRead(ULONG which, ULONG hdr, ULONG *err)
{
    volatile ULONG *q = (volatile ULONG *)RamAt(HFI_VA + 24 + 48 * which, 48);
    volatile ULONG *d = (volatile ULONG *)RamAt(HFI_VA + 0x1000 * (which + 1), 0x1000);
    BOOLEAN got = FALSE;
    for (ULONG n = 0; n < 256; n++) {
        ULONG m[4] = { 0 }, at = q[10], end = q[11], words;
        __dsb(_ARM64_BARRIER_SY);
        if (at == end || at >= 1024 || end >= 1024) break;
        words = (d[at] >> 8) & 0xFF;
        if (!words) break;
        for (ULONG i = 0; i < words; i++) {
            if (i < 4) m[i] = d[at];
            at = (at + 1) % 1024;
        }
        __dsb(_ARM64_BARRIER_SY);
        q[10] = ((at + 3) & ~3u) % 1024;
        __dsb(_ARM64_BARRIER_SY);
        if (((m[0] >> 16) & 0xF) == 1 && ((m[1] ^ hdr) & ~B(19)) == 0) { *err = m[2]; got = TRUE; }
        else if ((m[0] & 0xFF) == 100) SetDw(L"GmuError", m[1]);
    }
    return got;
}

static BOOLEAN HfiSend(ULONG id, const ULONG *msg, ULONG words)     // msg[0] is replaced by the header
{
    volatile ULONG *q = (volatile ULONG *)RamAt(HFI_VA + 24, 48);
    volatile ULONG *d = (volatile ULONG *)RamAt(HFI_VA + 0x1000, 0x1000);
    ULONG hdr = ((++gSeq & 0xFFF) << 20) | (words << 8) | id, at = q[11], err = ~0u, t;
    BOOLEAN got = FALSE;
    if (at >= 1024 || q[10] != at) return FALSE;    // the GMU has not taken the previous one
    for (ULONG i = 0; i < ((words + 3) & ~3u); i++) {
        d[at] = i == 0 ? hdr : i < words ? msg[i] : 0xFAFAFAFA;
        at = (at + 1) % 1024;
    }
    __dsb(_ARM64_BARRIER_SY);
    q[11] = at;
    __dsb(_ARM64_BARRIER_SY);
    Wr(H2G_SET, 1);
    for (t = 0; t < 1000000 && !got; t += 10) {
        KeStallExecutionProcessor(10);
        if (Rd(G2H_INFO) & 1) {
            Wr(G2H_CLR, 1);
            got = HfiRead(1, hdr, &err);
        } else if (Rd(GMU_INIT_RESULT) & 0xE00) break;      // its firmware stopped with an assertion
    }
    HfiRead(2, 0, &hdr);
    if (gAnsN + 3 <= ARRAYSIZE(gAns)) { gAns[gAnsN++] = id; gAns[gAnsN++] = got ? err : 0xDEAD; gAns[gAnsN++] = t; }
    return got && err == 0;
}

// ---- ACD: the chip slows its clock for a moment when the voltage dips. Without it the 3D core stopped for good now and then in games (from 967 MHz up or
// while the clock went up and down). The power processor is told once per start, the GMU at every power up. Values: this phone's device tree.
#define AOP          0x0C300000
#define AOP_UP       0x0000FFFF
static BOOLEAN gBclBad;
static ULONG gAcd = 2;                      // 2 = not asked yet, 1 = on, 0 = off

static BOOLEAN AopWait(ULONG off, ULONG want)
{
    __dsb(_ARM64_BARRIER_SY);
    Wr(0x0040600C, 0);                      // to client 0 (AOP), signal 0
    return WaitBits(AOP + off, 0xFFFFFFFF, want, 200000);
}

static ULONG AopTell(const char *text)      // 0 = taken
{
    ULONG buf[16] = { 0 }, at, size;
    if (Rd(AOP) != 0x4D41494C || Rd(AOP + 4) != 1) return 1;
    size = Rd(AOP + 0x34); at = Rd(AOP + 0x38);
    if (size < sizeof(buf) + 4 || (at & 3) || at < 0x3C || at + size > 0x400) return 2;
    if (Rd(AOP + 0x24) != AOP_UP || Rd(AOP + 0x28) != AOP_UP || Rd(AOP + 0x2C) != AOP_UP || Rd(AOP + 0x30) != AOP_UP) {    // nobody has opened it
        Wr(AOP + 0x10, Rd(AOP + 0x0C));
        Wr(AOP + 0x24, AOP_UP);
        if (!AopWait(0x28, AOP_UP)) return 3;
        Wr(AOP + 0x2C, AOP_UP);
        if (!AopWait(0x14, AOP_UP)) return 4;
        Wr(AOP + 0x18, AOP_UP);
        if (!AopWait(0x30, AOP_UP)) return 5;
    }
    if (Rd(AOP + at)) return 6;             // somebody else's message is under way
    for (ULONG i = 0; text[i] && i < sizeof(buf) - 1; i++) ((char *)buf)[i] = text[i];
    for (ULONG i = 0; i < ARRAYSIZE(buf); i++) Wr(AOP + at + 4 + 4 * i, buf[i]);
    Wr(AOP + at, sizeof(buf));
    Rd(AOP + at);
    if (!AopWait(at, 0)) { Wr(AOP + at, 0); return 7; }
    return 0;
}

static void AcdAsk(void)
{
    ULONG r;
    if (gAcd != 2) return;
    gAcd = 0;
    if (!GetDw(L"Acd", 1)) { SetDw(L"AcdState", 100); return; }
    if (GetDw(L"AcdTry", 0)) { SetDw(L"AcdState", 101); return; }   // the phone went down while this ran last time
    SetDw(L"AcdTry", 1);
    if (!NT_SUCCESS(ZwFlushKey(gKey))) return;
    r = AopTell("{class: gpu, res: acd, val: 1}");
    SetDw(L"AcdState", r);
    SetDw(L"AcdTry", 0);
    gAcd = r == 0;
}

static ULONG GmuTables(void)
{
    static const ULONG acdOn[4] = { 0, 12, 1, 0 };
    static const ULONG bclOn[4] = { 0, 11, 1, 1 };          // battery current limiter: the chip slows down by itself when the battery sags
    static const ULONG kAcd[69] = { 0, 1, 0xFFF0, 1, 12,           // version, speeds that have a value (4..15), 1 word each, how many
        0xC8285FFD, 0xC02E5FFD, 0xC02E5FFD, 0xA82E5FFD, 0x882C5FFD, 0xA82A5FFD, 0x882A5FFD, 0x882A5FFD, 0x882A5FFD, 0xA8295FFD, 0x88295FFD, 0x88295FFD };
    static const ULONG zero[2] = { 0, 0 };
    LONG c = GpuTemp(8);
    SetDw(L"TempStart", (ULONG)c);
    if (c >= TEMP_START) return 110;
    AcdAsk();
    if (!Mark(111)) return 111;
    gHfiUp = TRUE;
    if (!HfiSend(15, kPerf, ARRAYSIZE(kPerf))) return 111;
    if (!Mark(112)) return 112;
    if (!HfiSend(3, kBw, ARRAYSIZE(kBw))) return 112;
    if (gAcd == 1 && (!HfiSend(11, acdOn, 4) || !HfiSend(7, kAcd, ARRAYSIZE(kAcd)))) { gAcd = 0; SetDw(L"AcdState", 102); return 112; }  // next time without
    if (!gBclBad && GetDw(L"Bcl", 1) && !HfiSend(11, bclOn, 4)) { gBclBad = TRUE; SetDw(L"AcdState", 103); return 112; }
    if (!Mark(113)) return 113;
    if (!HfiSend(14, zero, 2)) return 113;
    if (!Mark(114)) return 114;
    if (!HfiSend(10, zero, 1)) return 114;
    Log(GMU_PWR_STATUS); Log(GMU_RPMH_STATE); Log(GX_GDSCR);
    if (Log(S_CB(GMU_CTX, CB_FSR)) & FSR_ALL) return 115;
    return 0;
}

static ULONG CorePower(void)
{
    static const ULONG vote[4] = { 0, 1, START_SPEED, START_BUS };
    LONG c, max = -9999;
    ULONG ms;
    if (!Mark(120)) return 120;
    gSpeed = START_SPEED;
    if (!HfiSend(30, vote, 4)) return 120;
    Log(GX_GDSCR); Log(GMU_PWR_STATUS);
    if (!Mark(121)) return 121;
    gCoreAsked = TRUE;
    Wr(H2G_SET, B(30));                     // "keep the 3D core powered"
    ms = WaitBits(G2H_INFO, B(31), B(31), 500000);
    Wr(G2H_CLR, B(31));
    Log(GX_GDSCR); Log(GMU_PWR_STATUS); Log(GMU_RPMH_STATE);
    if (!ms) return 121;
    if (!(Rd(GX_GDSCR) & B(31)) || (Rd(GMU_PWR_STATUS) & 3)) return 122;
    Wr(CX_BUSY_MASK, 0xFF000000);
    Wr(PWRC_SEL0, 0x19171320);              // how busy; the limiter's three steps (25, 58, 75 % slower)
    Wr(PWRC_ENABLE, 1);
    if (!Mark(123)) return 123;             // first access to the 3D core itself
    Log(RBBM_STATUS); Log(RBBM_INT_STATUS); Log(CP_RB_BASE);
    for (ms = 0; ms < 100; ms++) {
        c = GpuTemp(1);
        if (c > max) max = c;
        if (c >= TEMP_STOP || !(Rd(GX_GDSCR) & B(31))) break;
        KeStallExecutionProcessor(1000);
    }
    SetDw(L"TempMax", (ULONG)max);
    SetDw(L"CoreMs", ms);
    if (ms < 100) return 124;
    Log(RBBM_STATUS);
    if (Log(S_CB(GMU_CTX, CB_FSR)) & FSR_ALL) return 125;
    return 0;
}

// The polite way down: core released, GMU told to slumber. TRUE if it agreed and reports idle.
static BOOLEAN GmuSlumber(void)
{
    ULONG msg[3] = { 0, kBusOf[gSpeed], gSpeed };
    BOOLEAN ok;
    if (!gHfiUp || gCoreHung || (Rd(GMU_INIT_RESULT) & 0xE00)) return FALSE;
    Mark(130);
    if (gCoreAsked) { Wr(H2G_SET, B(31)); KeStallExecutionProcessor(5000); }
    if (gCoreAsked) Wr(PWRC_ENABLE, 0);
    ok = HfiSend(33, msg, 3);
    Wr(FENCE_CTRL, 0);
    Wr(GMU_FALNEXT_INTF, 1);
    ok &= WaitBits(AO_CX_BUSY, B(30), 0, 100000);
    Log(GX_GDSCR); Log(GMU_PWR_STATUS); Log(GMU_RPMH_STATE); Log(AO_CX_BUSY);
    return ok;
}

// Qualcomm's fallback: take the switch over from the GMU, then open it. Only after bus traffic is halted.
static BOOLEAN CoreOff(void)
{
    ULONG v = Log(GX_GDSCR);
    if (!(v & B(31))) return TRUE;
    if (gStage < 8) return FALSE;
    Mark(82);
    Wr(GX_GDSCR, v & ~B(0));
    WaitBits(GX_GDSCR, B(31), B(31), 1000);
    Wr(GX_GDSCR, Rd(GX_GDSCR) | B(0));
    SetDw(L"CoreForced", 1);
    return WaitBits(GX_GDSCR, B(31), 0, 10000);
}

// ---- 3D core: its memory, start, first command (stages 9 and 10) --------------------------------------------------------

#define C_APERTURE       0x0081C
#define C_RPTR           0x00806
#define C_WPTR           0x00807
#define C_SQE_CNTL       0x00815
#define C_GBIF_HALT      0x0000A
#define C_GBIF_HALT_ACK  0x0000B
#define ZAP_PLACE        0x9B09A000ULL
#define PAS_GPU          13

static ULONG gRingAt, gZapRes[10];

// 3D core registers by word number; never touched while its power switch is open
static ULONG Cr(ULONG w)
{
    if (!(Rd(GX_GDSCR) & B(31))) { gCoreLost = TRUE; return 0xDEAD0001; }
    return Rd(GPUR(w));
}
static void Cw(ULONG w, ULONG v)
{
    if (!(Rd(GX_GDSCR) & B(31))) { gCoreLost = TRUE; return; }
    Wr(GPUR(w), v);
}
static void CLog(ULONG w) { ULONG v = Cr(w); if (gRecN + 2 <= ARRAYSIZE(gRec)) { gRec[gRecN++] = GPUR(w); gRec[gRecN++] = v; } }

static ULONG OddParity(ULONG v) { return (0x9669 >> (0xF & (v ^ v >> 4 ^ v >> 8 ^ v >> 12 ^ v >> 16 ^ v >> 20 ^ v >> 24 ^ v >> 28))) & 1; }
static void Ring(ULONG v) { ((volatile ULONG *)(gCore + C_RING))[gRingAt] = v; gRingAt = (gRingAt + 1) & 0x1FFF; }
static void RingCmd(ULONG op, ULONG n) { Ring(7u << 28 | n | OddParity(n) << 15 | op << 16 | OddParity(op) << 23); }

// Hands the ring to the core; TRUE when it has read all of it, rests, and nothing faulted
static BOOLEAN RingRun(void)
{
    ULONG rp = ~0u, st = ~0u, ms;
    __dsb(_ARM64_BARRIER_SY);
    Cw(C_WPTR, gRingAt);
    for (ms = 0; ms < 500 && !gCoreLost; ms++) {
        for (ULONG i = 0; i < 20; i++) {
            KeStallExecutionProcessor(50);
            rp = Cr(C_RPTR);
            st = Cr(0x00012);
            if (rp == gRingAt && !(st & ~1u)) break;
        }
        if (rp == gRingAt && !(st & ~1u)) break;
        if (GpuTemp(1) >= TEMP_STOP) break;
    }
    CLog(C_RPTR); CLog(0x00012);
    if (!gCoreLost && rp == gRingAt && !(st & ~1u) && !(Log(S_CB(0, CB_FSR)) & FSR_ALL)) return TRUE;
    gCoreHung = TRUE;
    Log(S_CB(0, CB_FSR)); Log(S_CB(0, CB_FAR)); Log(S_CB(0, CB_FAR + 4)); Log(S_CB(0, CB_FSYNR0));
    CLog(0x0006A); CLog(0x008B5);
    for (ULONG p = 1; p <= 2; p++) {
        Cw(C_APERTURE, p << 12);
        CLog(0x008B3); CLog(0x008B7); CLog(0x0084F); CLog(0x008BB);
    }
    Cw(C_APERTURE, 0);
    return FALSE;
}

// Registers that commands from programs may not write (last column 0) or not touch at all (1)
static const struct { ULONG a, b, no; } kProt[] = {
    { 0x00000, 0x003A3, 0 },
    { 0x003B4, 0x0043F, 0 },
    { 0x00440, 0x0045F, 1 },
    { 0x00580, 0x005DF, 0 },
    { 0x005E0, 0x006FF, 1 },
    { 0x0074A, 0x0074F, 0 },
    { 0x00759, 0x0077F, 0 },
    { 0x00789, 0x00789, 0 },
    { 0x0078C, 0x0079F, 0 },
    { 0x00800, 0x00829, 1 },
    { 0x00837, 0x008E6, 1 },
    { 0x008E7, 0x009B0, 0 },
    { 0x008EC, 0x009AF, 1 },
    { 0x009B1, 0x00C01, 1 },
    { 0x00CE0, 0x00CE1, 0 },
    { 0x00DF0, 0x00DF0, 0 },
    { 0x00DF1, 0x00DF1, 1 },
    { 0x00E01, 0x00E01, 1 },
    { 0x00E03, 0x02E02, 1 },
    { 0x03C00, 0x03CC5, 1 },
    { 0x03CC6, 0x05CC5, 0 },
    { 0x08600, 0x087FF, 1 },
    { 0x08E00, 0x08EFF, 1 },
    { 0x08F00, 0x08F00, 0 },
    { 0x08F01, 0x090BF, 1 },
    { 0x09600, 0x097FF, 1 },
    { 0x0981A, 0x09AFF, 0 },
    { 0x09E00, 0x09FFF, 1 },
    { 0x0A600, 0x0A7FF, 1 },
    { 0x0AE00, 0x0AE06, 1 },
    { 0x0AE08, 0x0AE0E, 1 },
    { 0x0AE10, 0x0B17F, 1 },
    { 0x0B600, 0x0D5FF, 1 },
    { 0x0DC00, 0x0FBFF, 1 },
    { 0x0FC00, 0x11BFF, 0 },
    { 0x18400, 0x1843F, 1 },
    { 0x18440, 0x1857F, 0 },
    { 0x18580, 0x1A57F, 1 },
    { 0x1B400, 0x1D3FF, 1 },
    { 0x1F400, 0x1F877, 1 },
    { 0x1F878, 0x1FFFF, 0 },
    { 0x1F930, 0x1FC59, 1 },
    { 0x20000, 0x21FFF, 1 },
    { 0x27800, 0x2787F, 1 },
    { 0x27880, 0x27C01, 0 },
    { 0x27882, 0x27883, 1 },
    { 0x27C02, 0x27C02, 1 },
};

static ULONG ProtWord(ULONG i) { return kProt[i].a | (kProt[i].b - kProt[i].a) << 18 | kProt[i].no << 31; }

static void SysCache(BOOLEAN on);
static void Protect(void)
{
    ULONG last = ARRAYSIZE(kProt) - 1;
    for (ULONG p = 1; p <= 2; p++) {        // BR, BV
        Cw(C_APERTURE, p << 12);
        Cw(0x0084E, 0xB);                   // on, faults reported, the last span reaches to the end
        Cw(0x008A0 + 15, ProtWord(last));
    }
    Cw(C_APERTURE, 0);
    for (ULONG i = 0; i < last; i++) Cw(0x00850 + i, ProtWord(i));
    Cw(0x00850 + 63, ProtWord(last));
    CLog(0x00850); CLog(0x00850 + 63);
}

static ULONGLONG gPrrPa;                    // the "empty" page for tiled resources: 0 = none
// What the list from the iOS port lacks next to Qualcomm's own driver for this GPU (compared value by value on 28 Dec, after hangs with only the
// command reader and the cache busy). Registry Stock: bit 0 the cache's registers, bit 1 clock gating; default 3 = both.
static void StockRest(void)
{
    ULONG on = GetDw(L"Stock", 3), t = 0, now[4];
    if (on & 1) {
        Cw(0x00E01, 0x000A0000);            // UCHE_MODE_CNTL: the list has 80000
        Cw(0x00E04, 0x00080000);            // UCHE_CACHE_WAYS
        Cw(0x0AE6D, 0x0001FF00);            // SP_READ_SEL
    }
    if (on & 2) {                           // always last before the command processor runs
        Cw(0x0010B, 0x00000702);            // RBBM_CGC_0_PC: this family's clocks stay on for 8 cycles instead of 5
        Wr(GPUR(0x23B09), 0x00020000); Wr(GPUR(0x23B0A), 0x00010111); Wr(GPUR(0x23B0B), 0x00005555);     // GMUAO_CGC mode, delay, hysteresis
        Cw(0x0009A, 1);                     // RBBM_CLOCK_CNTL_GLOBAL
        Cw(0x0009B, 1);                     // RBBM_CGC_GLOBAL_LOAD_CMD
        Cw(0x0009C, 1);                     // RBBM_CGC_P2S_TRIG_CMD
        for (t = 1; t < 50 && !(Cr(0x0009F) & 1); t++) KeStallExecutionProcessor(2);
        if (t < 50) Cw(0x0009A, 0);
    }
    now[0] = Cr(0x00E01); now[1] = Cr(0x00E04); now[2] = Cr(0x0010B); now[3] = Cr(0x0009F) | t << 16;
    Set(L"StockNow", REG_BINARY, now, sizeof(now));
}

static ULONG CoreStart(void)
{
    ULONG a;
    if (!gPrrPa && GetDw(L"Prr", 1)) {      // stays for good
        PHYSICAL_ADDRESS lo, hi, z;
        void *p;
        lo.QuadPart = RAM_LOW; hi.QuadPart = RAM_HIGH; z.QuadPart = 0;
        p = MmAllocateContiguousNodeMemory(0x1000, lo, hi, z, PAGE_READWRITE | PAGE_WRITECOMBINE, MM_ANY_NODE_OK);
        if (p) {
            CleanInvalidate(p, 0x1000);
            RtlZeroMemory(p, 0x1000);
            __dsb(_ARM64_BARRIER_SY);
            gPrrPa = MmGetPhysicalAddress(p).QuadPart;
            if (!PaOk(gPrrPa)) { gPrrPa = 0; MmFreeContiguousMemory(p); }
        }
    }
    if (!Mark(140)) return 140;
    gCoreSmmu = TRUE;
    Wr(S_CB(0, CB_SCTLR), 0);
    Wr(S_CBA2R(0), 1);
    Wr(S_CBAR(0), (1u << 16) | (3u << 8) | (0xFu << 12));
    Wr(S_CB(0, CB_TCR2), 1u | (1u << 4) | (7u << 15));
    Wr(S_CB(0, CB_TCR), 25u | (1u << 8) | (1u << 10) | (3u << 12) | (1u << 23));
    Wr(S_CB(0, CB_TTBR0), (ULONG)gCorePa);
    Wr(S_CB(0, CB_TTBR0 + 4), (ULONG)(gCorePa >> 32));
    Wr(S_CB(0, CB_TTBR1), 0); Wr(S_CB(0, CB_TTBR1 + 4), 0);
    Wr(S_CB(0, CB_MAIR0), 0xF404FF44); Wr(S_CB(0, CB_MAIR1), 0);
    Wr(S_CB(0, CB_FSR), FSR_ALL);
    Wr(S_CB(0, CB_TLBIASID), 0);
    Wr(S_CB(0, CB_TLBSYNC), 1);
    if (!WaitBits(S_CB(0, CB_TLBSTATUS), 1, 0, 100000)) return 140;
    if (gPrrPa) { Wr(S_PRR_LOW, (ULONG)gPrrPa); Wr(S_PRR_HIGH, (ULONG)(gPrrPa >> 32)); }
    a = (Rd(S_CB(0, CB_ACTLR)) & ~0x323u) | (GetDw(L"Actlr", 0x303) & 0x303u) | (gPrrPa ? 0x20u : 0);      // reading ahead as Linux does for this GPU, empty page on
    Wr(S_CB(0, CB_ACTLR), a);
    SetDw(L"ActlrNow", Rd(S_CB(0, CB_ACTLR))); SetDw(L"PrrNow", Rd(S_PRR_LOW));
    Wr(S_CB(0, CB_SCTLR), 0x1127);          // as the GMU's, plus: serve others after a fault
    Wr(S_S2CR(0), 0); Wr(S_SMR(0), B(31) | 0);      // stream 0
    Wr(S_S2CR(2), 0); Wr(S_SMR(2), B(31) | 1);      // stream 1, the second compute queue
    if (Log(S_SMR(0)) != B(31) || Log(S_SMR(2)) != (B(31) | 1) || (Log(S_S2CR(0)) & 0x300FF) || (Rd(S_S2CR(2)) & 0x300FF)) return 141;
    if (!(Log(S_CB(0, CB_SCTLR)) & 1) || Rd(S_CB(0, CB_TTBR0)) != (ULONG)gCorePa) return 141;

    if (!Mark(142)) return 142;             // set-up registers
    for (ULONG i = 0; i < ARRAYSIZE(kCore); i++) {
        Cw(kCore[i].reg, kCore[i].val);
        if (kCore[i].reg == 0x03C45 || kCore[i].reg == C_GBIF_HALT) (void)Cr(kCore[i].reg);
    }
    if (gCoreLost) return 142;
    CLog(0x00816); CLog(0x00800); CLog(0x00802); CLog(0x00012);
    if (Cr(0x00816) != 0x01100000 || Cr(0x00800) != 0x01000000) return 142;
    Protect();
    SysCache(TRUE);
    StockRest();
    if (gCoreLost) return 142;

    if (!Mark(143)) return 143;             // command processor runs
    gCoreRuns = TRUE;
    Cw(C_SQE_CNTL, 1);
    KeStallExecutionProcessor(20000);
    CLog(0x00012); CLog(0x0006A); CLog(C_RPTR);
    if (Log(S_CB(0, CB_FSR)) & FSR_ALL) { gCoreHung = TRUE; return 143; }

    if (!Mark(144)) return 144;
    RingCmd(0x17, 1); Ring(1u << 27);       // CP_THREAD_CONTROL: no concurrent binning
    RingCmd(0x48, 7);                       // CP_ME_INIT
    Ring(0x14B); Ring(3); Ring(0x20000000); Ring(2); Ring(0x01400000); Ring(0); Ring(1u << 31);
    if (!RingRun()) return 144;
    SetDw(L"CoreInit", 1);
    return 0;
}

static BOOLEAN Pas(ULONG at, ULONG cmd, ULONGLONG info, ULONGLONG b, ULONGLONG c)
{
    ULONGLONG ans = ~0ULL;
    LONG rc = Scm3(0x42000000ULL | (2u << 8) | cmd, info, PAS_GPU, b, c, &ans);
    gZapRes[2 * at] = (ULONG)rc; gZapRes[2 * at + 1] = (ULONG)ans;
    return rc == 0 && ans == 0;
}

// Loaded once per boot, then left alone (Qualcomm's driver does the same). The mark is a key that Windows forgets at restart.
static BOOLEAN ZapLoaded(BOOLEAN set)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING s;
    HANDLE h;
    NTSTATUS st;
    RtlInitUnicodeString(&s, L"ZapLoaded");
    InitializeObjectAttributes(&oa, &s, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, gKey, NULL);
    st = set ? ZwCreateKey(&h, KEY_READ, &oa, 0, NULL, REG_OPTION_VOLATILE, NULL) : ZwOpenKey(&h, KEY_READ, &oa);
    if (!NT_SUCCESS(st)) return FALSE;
    ZwClose(h);
    return TRUE;
}

static BOOLEAN ZapLoad(void)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *m;
    if (ZapLoaded(FALSE)) { gZapOn = TRUE; return TRUE; }
    if (!Mark(150)) return FALSE;
    gZapTried = TRUE;
    // No give-up call first: one that succeeds makes the next reset of the phone take 3 minutes longer.
    if (!Mark(151)) return FALSE;
    if (!Pas(1, 1, 2 | 2 << 6, gCorePa + C_META, 0)) return FALSE;      // signature
    if (!Pas(2, 2, 3, ZAP_PLACE, 0x1000)) return FALSE;                 // place
    if (!Mark(152)) return FALSE;
    pa.QuadPart = ZAP_PLACE;
    m = (volatile UCHAR *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!m) return FALSE;
    for (ULONG i = 0; i < 0x1000; i += 4) {
        ULONG w = 0;
        for (ULONG k = 0; k < 4; k++) if (i + k < 0x3B4) w |= (ULONG)gZap[0x1000 + i + k] << (8 * k);
        *(volatile ULONG *)(m + i) = w;
    }
    __dsb(_ARM64_BARRIER_SY);
    MmUnmapIoSpace((PVOID)m, 0x1000);
    if (!Mark(153)) return FALSE;
    gZapOn = Pas(3, 5, 1, 0, 0);            // check and run
    if (gZapOn && !ZapLoaded(TRUE)) return FALSE;
    return gZapOn;
}

static ULONG CoreWord(void)
{
    volatile ULONG *test = (volatile ULONG *)(gCore + C_SCRATCH + 0x1000);
    if (!ZapLoad()) return 150;
    if (!Mark(155)) return 155;
    RingCmd(0x66, 1); Ring(0);              // CP_SET_SECURE_MODE: leave it
    if (!RingRun()) return 155;
    Cw(C_APERTURE, 1u << 12);
    Cw(0x08E09, 0x0C000000);                // RB_GC_GMEM_PROTECT
    Cw(C_APERTURE, 0);
    if (!Mark(156)) return 156;
    *test = 0;
    RingCmd(0x3D, 3); Ring(0x01301000); Ring(0); Ring(0x600DC0DE);      // CP_MEM_WRITE
    RingCmd(0x26, 0);                       // CP_WAIT_FOR_IDLE
    if (!RingRun()) return 156;
    __dsb(_ARM64_BARRIER_SY);
    SetDw(L"CoreWord", *test);
    return *test == 0x600DC0DE ? 0 : 157;
}

#include "../syscache.h"
static BOOLEAN gScOn, gScSet;
// The graphics chip's share of the system cache, 5.5 MB and 0.5 MB for its page tables, as KGSL does at every start (_llc_configure_gpu_scid).
// Registry Llcc=0: off. LlccTry stays 1 if the phone dies in here for the first time: then the next start leaves it alone.
static void SysCache(BOOLEAN on)
{
    static const LLCC_SLICE t[2] = { { 9, 1, 1, 1, 1, 5632, 0xFFFFFFFF }, { 11, 1, 1, 0, 0, 512, 0xFFFFFFFF } };
    ULONG e = 0;
    if (!on) {
        if (gScOn) for (ULONG i = 0; i < 2; i++) LlccSwitch(t[i].sid, FALSE);
        gScOn = FALSE;
        return;
    }
    gScOn = FALSE;
    if (!GetDw(L"Llcc", 1)) { SetDw(L"LlccState", 100); return; }
    if (!gScSet) {
        if (GetDw(L"LlccTry", 0)) { SetDw(L"LlccState", 101); return; }
        SetDw(L"LlccTry", 1);
        if (!NT_SUCCESS(ZwFlushKey(gKey))) return;
        e = LlccCheck();
        for (ULONG i = 0; i < 2 && !e; i++) e = LlccSetup(&t[i]);
    }
    for (ULONG i = 0; i < 2 && !e; i++) { e = LlccSwitch(t[i].sid, TRUE); if (!e) gScOn = TRUE; }
    if (!e) { Cw(0x03C02, 0x09249249); Cw(0x03C01, 0x02492500); }       // slice 9 for all of the chip's units; bit 8 = use these numbers
    SetDw(L"LlccState", e);
    if (!gScSet) { SetDw(L"LlccTry", 0); gScSet = e == 0; }
}

// Before the GMU takes the core's power away
static void CoreStop(void)
{
    if (!gCoreSmmu) return;
    Mark(160);
    if (gCoreRuns && (Rd(GX_GDSCR) & B(31))) {
        if (gCoreHung) {
            Cw(C_GBIF_HALT, 1);
            for (ULONG t = 0; t < 1000 && !(Cr(C_GBIF_HALT_ACK) & 1); t++) KeStallExecutionProcessor(10);
            CLog(C_GBIF_HALT_ACK);
        }
        Cw(C_SQE_CNTL, 0);
        KeStallExecutionProcessor(100);
        CLog(0x00012);
    }
    gZapOn = FALSE;                         // the signed file itself stays with the secure firmware, as under Android
    Set(L"ZapRes", REG_BINARY, gZapRes, sizeof(gZapRes));
}

// Qualcomm's suspend order: traffic halted, processor into reset, RPMh channel asleep.
// TRUE only if the halt was acknowledged and the reset reads back: then the GMU can not reach memory any more.
static BOOLEAN GmuStop(void)
{
    BOOLEAN ok = TRUE, idle = TRUE, sleep;
    if (!gGmuTouched) return TRUE;
    CoreStop();
    if (gGmuRan) SetDw(L"Slumber", GmuSlumber());
    Mark(80);
    if (gGmuRan) {
        Log(GMU_PWR_STATUS); Log(GMU_RPMH_STATE); Log(AO_INT_STATUS); Log(G2H_INFO); Log(AO_CX_BUSY); Log(GMU_GENERAL(9));
        Log(S_CB(GMU_CTX, CB_FSR)); Log(S_CB(GMU_CTX, CB_FAR)); Log(S_CB(GMU_CTX, CB_FSYNR0));
        Wr(GMU_FALNEXT_INTF, 1);
        for (ULONG i = 0; i < 10; i++) idle &= WaitBits(RSCC_TCS(i), B(0), B(0), 1000);
        SetDw(L"TcsIdle", idle);
        Wr(FENCE_STAT_CLR, 7);
        Wr(FENCE_CTRL, 0);
        Wr(GBIF_HALT, B(1));
        ok = WaitBits(GBIF_HALT_ACK, B(1), B(1), 100000);
        Log(GBIF_HALT_ACK);
        ok &= CoreOff();
    }
    Wr(GMU_RESET, 1);
    ok &= WaitBits(GMU_RESET, B(0), B(0), 1000);
    Mark(81);
    Wr(RSCC_REQ, B(0));
    sleep = WaitBits(RSCC_STATUS0, B(16), B(16), 100000);
    Log(RSCC_STATUS0);
    Wr(RSCC_REQ, 0);
    SetDw(L"RsccSleep", sleep);
    ok &= !(Log(GX_GDSCR) & B(31));
    Wr(G2H_MASK, 0xFFFFFFFF); Wr(AO_INT_MASK, 0xFFFFFFFF);
    Wr(G2H_CLR, 0xFFFFFFFF);  Wr(AO_INT_CLR, 0xFFFFFFFF);
    if (ok) SysCache(FALSE);
    if (ok) Wr(GBIF_HALT, 0);               // nobody left to ask for the bus; released only when that is certain
    SetDw(L"StopOk", ok);
    __dsb(_ARM64_BARRIER_SY);
    Set(L"GmuLog", REG_BINARY, RamAt(LOG_VA, 2048), 2048);
    Set(L"HfiHead", REG_BINARY, RamAt(HFI_VA, 168), 168);
    Set(L"HfiAns", REG_BINARY, gAns, gAnsN * 4);
    Set(L"HfiDebug", REG_BINARY, RamAt(HFI_VA + 0x3000, 1024), 1024);
    return ok;
}

static BOOLEAN MapAll(ULONG stage)
{
    for (ULONG i = 0; i < ARRAYSIZE(gWin); i++) {
        PHYSICAL_ADDRESS a;
        if (stage < gWin[i].from) continue;
        a.QuadPart = gWin[i].base;
        gWin[i].va = (volatile UCHAR *)MmMapIoSpaceEx(a, gWin[i].size, PAGE_READWRITE | PAGE_NOCACHE);
        if (!gWin[i].va) return FALSE;
    }
    return TRUE;
}

static void UnmapAll(void)
{
    for (ULONG i = 0; i < ARRAYSIZE(gWin); i++) {
        if (gWin[i].va) MmUnmapIoSpace((PVOID)gWin[i].va, gWin[i].size);
        gWin[i].va = NULL;
    }
}

#include "live.inc"

// As after loading, for another start. What belongs to the clients stays.
static void ResetState(void)
{
    gResult = gRecN = 0; gBad = FALSE;
    gGmuCfg = gHubCfg = gGemWas = gDdrWas = 0;
    gBusOn = gCxOurs = gPllOurs = gRcgOurs = FALSE;
    gClkDone = 0;
    gTables = 0; gSmmuTouched = gCoreSmmu = FALSE;
    gTcmWords = gRamBytes = 0;
    gGmuTouched = gGmuRan = FALSE;
    gHfiUp = gCoreAsked = FALSE;
    gCoreRuns = gCoreHung = gCoreLost = gZapOn = gZapTried = FALSE;
    gSeq = gAnsN = gRingAt = 0; gSpeed = START_SPEED;
    RtlZeroMemory(gAns, sizeof(gAns)); RtlZeroMemory(gZapRes, sizeof(gZapRes));
}

static void Run(ULONG stage)
{
    ULONG result = 0;

    gStage = stage;
    if ((stage >= 5 && !MemPrepare()) || (stage >= 9 && !CorePrepare())) { MemFree(); SetDw(L"Result", 60); return; }
    if (!MapAll(stage)) { UnmapAll(); MemFree(); SetDw(L"Result", 1); return; }
    if (!Mark(1)) { UnmapAll(); MemFree(); SetDw(L"Result", 2); return; }
    Log(GCC_VOTE); Log(GCC_CFG_AHB); Log(GCC_GEMNOC); Log(GCC_DDRSS);
    if (stage >= 2) {
        if (!BusVotes()) result = 10;
        else if (!CxOn()) result = 20;
        else if (stage >= 3) {
            if (!ClocksOn()) result = 30;
            else if (!Counter()) result = 40;
            else if (stage >= 4 && !SmmuLook()) result = 50;
            else if (stage >= 5) {
                result = GmuMemory();
                if (!result && stage >= 6) result = GmuStart();
                if (!result && stage >= 7) result = GmuTables();
                if (!result && stage >= 8) result = CorePower();
                if (!result && stage >= 9) result = CoreStart();
                if (!result && stage >= 10) result = CoreWord();
            }
        }
        gResult = result;
        if (stage >= 11 && !result && !gBad) {  // all of it works: leave it on
            gDead = DEAD_NO;
            *(volatile ULONG *)(gCore + C_SCRATCH + 0x100) = Done();
            *(volatile ULONG *)(gCore + C_SCRATCH + 0x108) = Done();
            __dsb(_ARM64_BARRIER_SY);
            for (CLIENT *c = gClients; c; c = c->next) c->root[0] = (gCorePa + 0x1000) | 3;
            __dsb(_ARM64_BARRIER_SY);
            gCur = NULL;
            gDown = FALSE;
            ExSetTimerResolution(10000, TRUE);
            SetDw(L"Result", 0);
            SetDw(L"Dead", 0);
            Mark(200);
            return;
        }
        Down(stage);
        return;
    }
    UnmapAll();
    Set(L"Rec", REG_BINARY, gRec, gRecN * 4);
    SetDw(L"UndoOk", 1);
    SetDw(L"Result", result | (gBad ? 0x1000 : 0));
    Mark(100);
}

// Everything off and given back, once. TRUE if every step reads back as done.
static BOOLEAN Down(ULONG stage)
{
    BOOLEAN undo;
    Mark(90);
    undo = GmuStop();                       // no traffic, processor in reset
    undo &= SmmuOff();                      // stream entries and contexts gone, before any clock or power goes
    undo &= Undo();
    if (!gDown) ExSetTimerResolution(0, FALSE);
    gDown = TRUE;
    gCur = NULL;
    if (stage >= 5) {
        if (undo) {
            MemFree();                      // proven unreachable: safe to hand back
        } else {
            gReachable = TRUE;
            SetDw(L"KeptMemory", 1);        // never free what the GPU block might still reach; restart the phone
        }
    }
    if (gBad) gResult |= 0x1000;
    UnmapAll();
    Set(L"Rec", REG_BINARY, gRec, gRecN * 4);
    SetDw(L"UndoOk", undo);
    SetDw(L"Result", gResult);
    Mark(100);
    return undo;
}

static VOID Unload(PDRIVER_OBJECT D)
{
    UNREFERENCED_PARAMETER(D);
    if (!gKey) return;                      // stages 0..10: nothing is left mapped, allocated or powered
    DeviceDown();                           // no client is left when Windows calls this
    GpuLock();
    if (!gDown) Down(11);
    GpuUnlock();
    BbClose(0x4000);
    ZwClose(gKey);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT D, PUNICODE_STRING RegPath)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING s;
    ULONG stage, arm;
    NTSTATUS st;

    D->DriverUnload = Unload;
    InitializeObjectAttributes(&oa, RegPath, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    st = ZwOpenKey(&gKey, KEY_ALL_ACCESS, &oa);
    if (!NT_SUCCESS(st)) return st;
    stage = GetDw(L"Stage", 0);
    arm = GetDw(L"Arm", 0);
    SetDw(L"Ver", NXGPU_VER);
    SetDw(L"Result", 0xFFFFFFFF);
    SetDw(L"Hz", 0);
    SetDw(L"Mark", 0);
    SetDw(L"KeptMemory", 0);
    if (stage >= 6) { SetDw(L"Scm", ~0u); SetDw(L"InitResult", 0); SetDw(L"HfiStatus", 0); SetDw(L"StopOk", 0); SetDw(L"RsccSleep", 0); SetDw(L"TcsIdle", 0);
        SetDw(L"Slumber", 0); SetDw(L"TempStart", 0); SetDw(L"TempMax", 0); SetDw(L"CoreMs", 0); SetDw(L"CoreForced", 0); SetDw(L"GmuError", 0); SetDw(L"CoreInit", 0); SetDw(L"CoreWord", 0); SetDw(L"Dead", 0); }

    if (stage == 0) {
        SetDw(L"Result", 0);
    } else if (stage == 12) {               // nothing is touched before the first job
        KeInitializeMutex(&gLock, 0);
        gOnDemand = gQuick = TRUE;
        BbOpen(0, 0x4000, BB_GMAGIC);
        SetDw(L"Ups", 0);
        if (DeviceUp(D)) { SetDw(L"Result", 0); return STATUS_SUCCESS; }
        SetDw(L"Result", 201);
    } else if (stage <= 11 && arm == stage) {
        RtlInitUnicodeString(&s, L"Arm");
        KeInitializeMutex(&gLock, 0);
        if (NT_SUCCESS(ZwDeleteValueKey(gKey, &s)) && NT_SUCCESS(ZwFlushKey(gKey))) {
            Run(stage);
            if (!gDown) {
                if (DeviceUp(D)) return STATUS_SUCCESS;     // the key stays open: the stop reports through it
                Down(stage);
                SetDw(L"Result", 200);
            }
        }
        else
            SetDw(L"Result", 3);
    } else {
        SetDw(L"Result", 4);                // not armed
    }
    ZwClose(gKey);
    gKey = NULL;
    return STATUS_SUCCESS;
}
void *volatile NxRelocAnchor = (void *)DriverEntry;
