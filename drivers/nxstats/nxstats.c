// NX789J SoC sleep statistics (read-only): Qualcomm "sleep_stats" records in SMEM (same layout as Linux qcom_stats:
// u32 stat_type, u32 count, u64 last_entered, u64 last_exited, u64 accumulated; 19.2 MHz ticks).
// Items: 631 apss (global partition), 605 modem, 606 adsp, 607 cdsp, 609 gpu, 610 display. Runs once at load and
// publishes <name>Type/<name>Count/<name>AccMs/<name>Last under the service key, then idles (unload = nothing).
#include <ntddk.h>

#define SMEM_BASE 0x81D00000ULL
#define SMEM_SIZE 0x200000

static volatile UCHAR *gSmem;
static ULONG Rd32(volatile UCHAR *p) { return *(volatile ULONG *)p; }

static void RegSet(HANDLE h, PCWSTR n, ULONG v)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, n);
    ZwSetValueKey(h, &s, 0, REG_DWORD, &v, sizeof(v));
}

// find partition for hosts (a,b); global = 0xFFFE/0xFFFE
static volatile UCHAR *Part(USHORT a, USHORT b, ULONG *size, ULONG *cl)
{
    volatile UCHAR *t = gSmem + SMEM_SIZE - 0x1000;
    ULONG n, i;
    if (Rd32(t) != 0x434F5424) return NULL;
    n = Rd32(t + 8);
    for (i = 0; i < n && i < 64; i++) {
        volatile UCHAR *e = t + 32 + i * 48;
        ULONG off = Rd32(e), sz = Rd32(e + 4), hosts = Rd32(e + 12);
        USHORT h0 = (USHORT)(hosts & 0xFFFF), h1 = (USHORT)(hosts >> 16);
        if (!((h0 == a && h1 == b) || (h0 == b && h1 == a))) continue;
        if (!off || off + sz > SMEM_SIZE || Rd32(gSmem + off) != 0x54525024) return NULL;
        *size = sz; *cl = Rd32(e + 16);
        return gSmem + off;
    }
    return NULL;
}

static volatile UCHAR *Get(volatile UCHAR *hdr, ULONG psize, ULONG cl, ULONG item, ULONG *isz)
{
    ULONG fu = Rd32(hdr + 12), fc = Rd32(hdr + 16), off = 32, g;
    for (g = 0; off + 16 <= fu && off < psize && g < 1024; g++) {
        volatile UCHAR *e = hdr + off;
        ULONG w0 = Rd32(e), sz = Rd32(e + 4), w2 = Rd32(e + 8);
        if ((w0 & 0xFFFF) != 0xA5A5) break;
        if ((w0 >> 16) == item) { *isz = sz - (w2 & 0xFFFF); return e + 16 + (w2 >> 16); }
        off += 16 + (w2 >> 16) + sz;
    }
    if (cl && cl <= 4096 && Rd32(hdr + 8) <= psize) {
        ULONG hl = (16 + cl - 1) & ~(cl - 1);
        LONG o = (LONG)Rd32(hdr + 8) - (LONG)hl;
        for (g = 0; o > (LONG)fc && o >= 32 && g < 1024; g++) {
            volatile UCHAR *e = hdr + o;
            ULONG w0 = Rd32(e), sz = Rd32(e + 4), w2 = Rd32(e + 8);
            if ((w0 & 0xFFFF) != 0xA5A5) break;
            if ((w0 >> 16) == item) { *isz = sz - (w2 & 0xFFFF); return e - sz; }
            o -= (LONG)(sz + hl);
        }
    }
    return NULL;
}

static void Pub(HANDLE h, PCWSTR name, volatile UCHAR *p, ULONG sz)
{
    WCHAR b[48];
    UNICODE_STRING u;
    ULONGLONG acc;
    static const PCWSTR sfx[4] = { L"Type", L"Count", L"AccMs", L"Size" };
    ULONG v[4], i;
    if (!p || sz < 32) { v[0] = v[1] = v[2] = 0; v[3] = p ? sz : 0xFFFFFFFF; }
    else {
        acc = (ULONGLONG)Rd32(p + 24) | ((ULONGLONG)Rd32(p + 28) << 32);
        v[0] = Rd32(p); v[1] = Rd32(p + 4); v[2] = (ULONG)(acc / 19200); v[3] = sz;
    }
    for (i = 0; i < 4; i++) {
        u.Buffer = b; u.Length = 0; u.MaximumLength = sizeof(b);
        RtlAppendUnicodeToString(&u, name); RtlAppendUnicodeToString(&u, sfx[i]);
        b[u.Length / 2] = 0;
        RegSet(h, b, v[i]);
    }
}

static void Unload(PDRIVER_OBJECT d) { UNREFERENCED_PARAMETER(d); }

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    static const struct { PCWSTR n; ULONG item; USHORT host; } it[] = {
        { L"apss", 631, 0xFFFE }, { L"modem", 605, 1 }, { L"adsp", 606, 2 }, { L"cdsp", 607, 5 },
        { L"gpu", 609, 0xFFFE }, { L"disp", 610, 0xFFFE },
    };
    HANDLE h;
    OBJECT_ATTRIBUTES oa;
    PHYSICAL_ADDRESS pa;
    ULONG i, psz, cl, isz;
    volatile UCHAR *hdr, *p;

    d->DriverUnload = Unload;
    InitializeObjectAttributes(&oa, reg, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_ALL_ACCESS, &oa))) return STATUS_UNSUCCESSFUL;
    pa.QuadPart = SMEM_BASE;
    gSmem = MmMapIoSpaceEx(pa, SMEM_SIZE, PAGE_READONLY | PAGE_NOCACHE);
    if (gSmem) {
        for (i = 0; i < sizeof(it) / sizeof(it[0]); i++) {
            p = NULL; isz = 0;
            hdr = Part(0xFFFE, 0xFFFE, &psz, &cl);
            if (hdr) p = Get(hdr, psz, cl, it[i].item, &isz);
            if (!p && it[i].host != 0xFFFE) { hdr = Part(0, it[i].host, &psz, &cl); if (hdr) p = Get(hdr, psz, cl, it[i].item, &isz); }
            Pub(h, it[i].n, p, isz);
        }
        MmUnmapIoSpace((PVOID)gSmem, SMEM_SIZE);
    }
    RegSet(h, L"Mapped", gSmem != NULL);
    ZwClose(h);
    return STATUS_SUCCESS;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
