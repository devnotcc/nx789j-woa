// NX789J CPU clock control from Windows via CPUCP's SCMI performance protocol (shmem 0x17B4E000, doorbell 0x17830104;
// see tools/cpufreq for the UEFI version). Reads DWORDs Domain/Level from its service key, sets that level (if Level
// is present), and writes SetStatus/GetStatus/GetLevel back. Windows itself does not use this SCMI channel.
#include <ntddk.h>

static volatile UCHAR *gShm;
static volatile UCHAR *gDb;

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

static void RegSet(HANDLE h, PCWSTR n, ULONG v)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, n);
    ZwSetValueKey(h, &s, 0, REG_DWORD, &v, sizeof(v));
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

static void Unload(PDRIVER_OBJECT d) { UNREFERENCED_PARAMETER(d); }

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    HANDLE h;
    OBJECT_ATTRIBUTES oa;
    PHYSICAL_ADDRESS pa;
    ULONG domain = 1, level = 0, lv = 0, set[2];

    d->DriverUnload = Unload;
    InitializeObjectAttributes(&oa, reg, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_ALL_ACCESS, &oa))) return STATUS_UNSUCCESSFUL;

    pa.QuadPart = 0x17B4E000;
    gShm = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = 0x17830000;
    gDb = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    if (gShm && gDb) {
        RegGet(h, L"Domain", &domain);
        if (RegGet(h, L"Level", &level) && domain < 2 && level < 16) {
            set[0] = domain;
            set[1] = level;
            RegSet(h, L"SetStatus", (ULONG)Scmi(0x7, set, 2, NULL));
            KeStallExecutionProcessor(50);
        }
        RegSet(h, L"GetStatus", (ULONG)Scmi(0x8, &domain, 1, &lv));
        RegSet(h, L"GetLevel", lv);
    }
    if (gShm) MmUnmapIoSpace((PVOID)gShm, 0x1000);
    if (gDb) MmUnmapIoSpace((PVOID)gDb, 0x1000);
    ZwClose(h);
    return STATUS_SUCCESS;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
