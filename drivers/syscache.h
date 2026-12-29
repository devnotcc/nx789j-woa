// The system cache (8 MB between everything on the chip and the memory). Android gives the graphics chip and the processor a share of it when they
// start; nobody did under Windows, so every access went to the memory. Numbers: this phone's own table (llcc-qcom.ko, sun_data), registers as in
// Linux' llcc-qcom.c for version 6. Never read other registers of this block than the ones used here: that stops the phone (2026-12-29).
#define LLCC_OR   0x26800000ULL                 // writes go to all four parts, reads give the OR of them
#define LLCC_AND  0x26C00000ULL                 // the AND of them
typedef struct { UCHAR sid, prio, fixed, writeScid, writeCacheable; USHORT capKb; ULONG bonus; } LLCC_SLICE;

static volatile ULONG *LlccMap(ULONGLONG pa)
{
    PHYSICAL_ADDRESS a; a.QuadPart = (LONGLONG)pa;
    return (volatile ULONG *)MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
}
static BOOLEAN LlccWait(volatile ULONG *r, ULONG mask, ULONG want)
{
    for (ULONG i = 0; i < 200; i++) { if ((*r & mask) == want) return TRUE; KeStallExecutionProcessor(1); }
    return FALSE;
}
// 0 = right version, four parts
static ULONG LlccCheck(void)
{
    volatile ULONG *p = LlccMap(LLCC_OR + 0x64000);
    ULONG v, s;
    if (!p) return 1;
    v = p[0]; s = p[3];
    MmUnmapIoSpace((PVOID)p, 0x1000);
    return (v >> 24) != 6 ? 2 : (s >> 28) != 4 ? 3 : 0;
}
static ULONG LlccSetup(const LLCC_SLICE *t)
{
    volatile ULONG *a = LlccMap(LLCC_OR + 0x41000), *b = LlccMap(LLCC_OR + 0x42000);
    ULONG o = 0x40u * t->sid / 4, w = t->sid / 32, bit = 1u << (t->sid % 32), r = 4;
    if (a && b) {
        a[o] = 0;                                               // reserved ways
        a[o + 2] = t->bonus;
        a[o + 4] = ((ULONG)t->fixed << 8) | ((ULONG)t->prio << 12);
        a[o + 5] = (ULONG)t->capKb * 1024 / 4 / 64;             // lines in each of the four parts
        b[0x80 / 4 + w] = t->writeScid ? b[0x80 / 4 + w] | bit : b[0x80 / 4 + w] & ~bit;
        b[0x88 / 4 + w] = t->writeCacheable ? b[0x88 / 4 + w] | bit : b[0x88 / 4 + w] & ~bit;
        r = 0;
    }
    if (a) MmUnmapIoSpace((PVOID)a, 0x1000);
    if (b) MmUnmapIoSpace((PVOID)b, 0x1000);
    return r;
}
// 0 = done
static ULONG LlccSwitch(ULONG sid, BOOLEAN on)
{
    volatile ULONG *p = LlccMap(LLCC_OR + 0x1000ULL * sid), *q = LlccMap(LLCC_AND + 0x1000ULL * sid);
    ULONG v = on ? 2 : 4, r = 5;
    if (p && q) {
        p[0] = v | 1; p[0] = v;
        r = !LlccWait(q + 1, 1u << 4, 1u << 4) ? 6 : !LlccWait(p + 1, on ? 2 : 1, 0) ? 7 : 0;
        p[2] = 1;
    }
    if (p) MmUnmapIoSpace((PVOID)p, 0x1000);
    if (q) MmUnmapIoSpace((PVOID)q, 0x1000);
    return r;
}
