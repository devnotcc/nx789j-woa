// Measures ways to get physical memory in the range the GPU may use; writes the times to its registry key and leaves (start "fails" on purpose).
#include <ntifs.h>
DRIVER_INITIALIZE DriverEntry;
void *volatile NxRelocAnchor = (void *)DriverEntry;
#define RAM_LOW      0x8C0000000LL
#define RAM_HIGH     0xAAFFFFFFFLL
static ULONGLONG Us(void) { LARGE_INTEGER f, t = KeQueryPerformanceCounter(&f); return (ULONGLONG)t.QuadPart * 1000000 / f.QuadPart; }
NTSTATUS DriverEntry(PDRIVER_OBJECT D, PUNICODE_STRING path)
{
    static const struct { UCHAR all; ULONG flags, skip; } k[] = {
        { 0, MM_ALLOCATE_FULLY_REQUIRED, 0 }, { 1, MM_ALLOCATE_FULLY_REQUIRED, 0 }, { 1, MM_ALLOCATE_FULLY_REQUIRED | MM_ALLOCATE_PREFER_CONTIGUOUS, 0 },
        { 0, MM_ALLOCATE_FULLY_REQUIRED | MM_ALLOCATE_PREFER_CONTIGUOUS, 0 },
        { 1, MM_ALLOCATE_FULLY_REQUIRED | MM_ALLOCATE_REQUIRE_CONTIGUOUS_CHUNKS, 0x10000 }, { 1, MM_ALLOCATE_FULLY_REQUIRED | MM_ALLOCATE_REQUIRE_CONTIGUOUS_CHUNKS, 0x200000 },
        { 0, MM_ALLOCATE_FULLY_REQUIRED | MM_ALLOCATE_REQUIRE_CONTIGUOUS_CHUNKS, 0x10000 }, { 0, MM_ALLOCATE_FULLY_REQUIRED | MM_ALLOCATE_REQUIRE_CONTIGUOUS_CHUNKS, 0x200000 } };
    static const ULONG size[] = { 0x10000, 0x100000, 0x400000, 0x2000000 };
    OBJECT_ATTRIBUTES oa; HANDLE h; UNICODE_STRING n;
    static ULONG r[8][4][4];                // us on average, longest, got, pages outside the range in 1/1000
    UNREFERENCED_PARAMETER(D);
    for (ULONG v = 0; v < ARRAYSIZE(k); v++) for (ULONG s = 0; s < ARRAYSIZE(size); s++) {
        PMDL m[12]; ULONGLONG sum = 0; ULONG out = 0, pages = 0, cont = 0;
        if (k[v].skip > size[s]) continue;
        for (ULONG i = 0; i < 12; i++) {
            PHYSICAL_ADDRESS lo, hi, sk; ULONGLONG t0 = Us();
            lo.QuadPart = k[v].all ? 0 : RAM_LOW; hi.QuadPart = k[v].all ? -1 : RAM_HIGH; sk.QuadPart = k[v].skip;
            m[i] = MmAllocatePagesForMdlEx(lo, hi, sk, size[s], MmCached, k[v].flags);
            t0 = Us() - t0; sum += t0; if (t0 > r[v][s][1]) r[v][s][1] = (ULONG)t0;

        }
        for (ULONG i = 0; i < 12; i++) if (m[i]) {
            PPFN_NUMBER p = MmGetMdlPfnArray(m[i]);
            for (ULONG j = 0; j < MmGetMdlByteCount(m[i]) >> 12; j++, pages++) if (p[j] < RAM_LOW >> 12 || p[j] > RAM_HIGH >> 12) out++;
            for (ULONG j = 0; j + 16 <= MmGetMdlByteCount(m[i]) >> 12; j += 16) {
                ULONG q; for (q = 1; q < 16 && p[j + q] == p[j] + q; q++) ;
                if (q == 16 && !(p[j] & 15)) cont += 16;
            }
            MmFreePagesFromMdl(m[i]); ExFreePool(m[i]);
        }
        r[v][s][0] = (ULONG)(sum / 12); r[v][s][2] = pages ? cont * 100 / pages : 0; r[v][s][3] = pages ? out * 1000 / pages : 0;
    }
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_WRITE, &oa))) { RtlInitUnicodeString(&n, L"Times"); ZwSetValueKey(h, &n, 0, REG_BINARY, r, sizeof(r)); ZwClose(h); }
    return STATUS_UNSUCCESSFUL;
}
