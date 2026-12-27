// Black box: the last 64 KB of the screen's reserved memory (0xFC800000 + 0x2B00000), which Windows does not manage and the
// display never reads. It survives the phone's memory-dump mode: tools/dump_reset_serial.py saves it before the reset.
//  +0x0000  nxgpu: 64 words of state (bbG) and, from +0x100, the last 512 register accesses { address | 1 write, value, us, cpu }
//  +0x4000  nxdisp: 64 words of state, from +0x4100 text, 32 KB in a ring (word 1 = bytes written so far)
#pragma once
#define BB_PA     0xFF2F0000ULL
#define BB_SIZE   0x10000u
#define BB_GMAGIC 0x3142584Eu   // NXB1
#define BB_DMAGIC 0x3242584Eu   // NXB2
#define BB_RING   512u
#define BB_TEXT   0x8000u
static volatile ULONG *gBb;
static __forceinline ULONG BbUs(void)
{
    LARGE_INTEGER f, t = KeQueryPerformanceCounter(&f);
    return (ULONG)((ULONGLONG)t.QuadPart * 1000000 / (ULONGLONG)f.QuadPart);
}
static void BbOpen(ULONG at, ULONG size, ULONG magic)
{
    PHYSICAL_ADDRESS a;
    volatile ULONG *p;
    a.QuadPart = BB_PA + at;
    p = MmMapIoSpaceEx(a, size, PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (!p) return;
    for (ULONG i = 0; i < size / 4; i++) p[i] = 0;
    p[0] = magic;
    __dsb(_ARM64_BARRIER_SY);
    gBb = p;
}
static void BbClose(ULONG size)
{
    volatile ULONG *p = gBb;
    gBb = NULL;
    if (p) MmUnmapIoSpace((PVOID)p, size);
}
static __forceinline void BbSet(ULONG word, ULONG v) { if (gBb) { gBb[word] = v; __dsb(_ARM64_BARRIER_SY); } }
