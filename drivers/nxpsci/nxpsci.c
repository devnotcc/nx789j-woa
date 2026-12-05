// NX789J PSCI probe: PSCI_VERSION, PSCI_FEATURES(CPU_SUSPEND), optional SET_SUSPEND_MODE (SetMode), then CPU_SUSPEND(param) once per param in
// Params0..Params3 (service key; retention-type params only, they return on the next interrupt) and records
// Ret<n> (PSCI status) and Us<n> (time spent in the call). Results under the service key; driver stays loaded
// only for the probe (returns STATUS_SUCCESS, unload does nothing).
#include <ntddk.h>

static LONGLONG Smc(ULONGLONG fid, ULONGLONG a1, ULONGLONG a2, ULONGLONG a3)
{
    register ULONGLONG x0 __asm__("x0") = fid;
    register ULONGLONG x1 __asm__("x1") = a1;
    register ULONGLONG x2 __asm__("x2") = a2;
    register ULONGLONG x3 __asm__("x3") = a3;
    __asm__ volatile("smc #0"
                     : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
                     :
                     : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17",
                       "memory");
    return (LONGLONG)x0;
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

// SET_SUSPEND_MODE is DENIED while any core is suspended: run it from an IPI broadcast, every core spinning
static volatile LONG gArrive, gDone;
static LONG gMode, gModeRet;
static ULONG_PTR SetModeIpi(ULONG_PTR ctx)
{
    LONG n = (LONG)ctx;
    InterlockedIncrement(&gArrive);
    while (gArrive < n) YieldProcessor();
    if (KeGetCurrentProcessorNumberEx(NULL) == 0) {
        gModeRet = (LONG)Smc(0x8400000F, (ULONGLONG)gMode, 0, 0);
        InterlockedExchange(&gDone, 1);
    } else {
        while (!gDone) YieldProcessor();
    }
    return 0;
}

static void Unload(PDRIVER_OBJECT d) { UNREFERENCED_PARAMETER(d); }

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    static const PCWSTR pn[4] = { L"Params0", L"Params1", L"Params2", L"Params3" };
    static const PCWSTR rn[4] = { L"Ret0", L"Ret1", L"Ret2", L"Ret3" };
    static const PCWSTR un[4] = { L"Us0", L"Us1", L"Us2", L"Us3" };
    HANDLE h;
    OBJECT_ATTRIBUTES oa;
    ULONG i, p;
    LARGE_INTEGER f, t0, t1;

    d->DriverUnload = Unload;
    InitializeObjectAttributes(&oa, reg, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_ALL_ACCESS, &oa))) return STATUS_UNSUCCESSFUL;
    RegSet(h, L"Version", (ULONG)Smc(0x84000000, 0, 0, 0));
    RegSet(h, L"FeatSuspend", (ULONG)Smc(0x8400000A, 0xC4000001, 0, 0));
    RegSet(h, L"FeatSetMode", (ULONG)Smc(0x8400000A, 0x8400000F, 0, 0));
    RegSet(h, L"FeatStat", (ULONG)Smc(0x8400000A, 0xC4000010, 0, 0));
    RegSet(h, L"Cpu", KeGetCurrentProcessorNumberEx(NULL));
    if (RegGet(h, L"SetMode", &p) && p < 2) {   // 0 = PC, 1 = OSI
        gMode = (LONG)p; gArrive = 0; gDone = 0; gModeRet = 0x7FFF;
        KeIpiGenericCall(SetModeIpi, (ULONG_PTR)KeQueryActiveProcessorCountEx(ALL_PROCESSOR_GROUPS));
        RegSet(h, L"SetModeRet", (ULONG)gModeRet);
    }
    for (i = 0; i < 4; i++) {
        if (!RegGet(h, pn[i], &p)) continue;
        if (p & 0x40000000) { RegSet(h, rn[i], 0xBAD0BAD0); continue; }   // refuse power-down types
        t0 = KeQueryPerformanceCounter(&f);
        RegSet(h, rn[i], (ULONG)Smc(0xC4000001, p, 0, 0));
        t1 = KeQueryPerformanceCounter(NULL);
        RegSet(h, un[i], (ULONG)((t1.QuadPart - t0.QuadPart) * 1000000 / f.QuadPart));
    }
    ZwClose(h);
    return STATUS_SUCCESS;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
