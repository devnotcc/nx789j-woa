// nxufs: trains the storage link. Windows' storufs asks for the training of the receivers only at gear 4 ("== 4"), this phone's storage runs at gear 5 and
// stays untrained: fine while cool, silent for 30 s and more when the chip is hot. Linux asks for it from gear 4 up (ufshcd_dme_configure_adapt).
// Stays loaded: looks every 2 s (10 us) and trains when it finds the link untrained, so after a start and after every reset of the controller by storufs.
// The training takes 0.3 ms, in a moment without open requests, all processors waiting. Same speed as before (4.4 GB/s). Before: 30 s without an answer
// within 0.1 GB at 107 C; after: 84 GB in 45 s at 107..110 C (2026-12-29).
// Registry: On (1), Out: State (1 trained, 2 not yet, 3 not gear 4/5 rate B, 4 it failed), Trained (how often), Step, Err, UsHeld, Before, After.
// Test (only with On = 0): Do = 1 once with Gear (0 = as it is) and Adapt (1 train, 3 none).
#include <ntddk.h>
#define R(o) (*(volatile ULONG *)(gU + (o)))
static volatile UCHAR *gU;
static ULONG gGear, gAdapt, gDo, gStep, gHeld, gHcs, gPwr, gBefore[6], gAfter[6], gErr;
static const ULONG kAttr[6] = { 0x1583, 0x1568, 0x156A, 0x15D4, 0x1571, 0x15D3 };
static volatile LONG gOwner, gDone;
static BOOLEAN gLook;                                   // only look at the training setting
static HANDLE gKey; static PVOID gThread; static KEVENT gStop; static ULONG gTrained;

static BOOLEAN Until(ULONG reg, ULONG mask, ULONG want, ULONG us)
{
    for (; us; us--) { if ((R(reg) & mask) == want) return TRUE; KeStallExecutionProcessor(1); }
    return FALSE;
}
// one command to the link layer; 0 = fine
static ULONG Uic(ULONG cmd, ULONG attr, ULONG *val)
{
    ULONG r;
    if (!Until(0x30, 8, 8, 1000)) return 0x100;
    R(0x20) = 0x400;                                    // forget an old "command done"
    R(0x94) = attr << 16; R(0x98) = 0; R(0x9C) = *val;
    __dsb(_ARM64_BARRIER_SY);
    R(0x90) = cmd;
    if (!Until(0x20, 0x400, 0x400, 3000)) return 0x200;
    r = R(0x98) & 0xFF; *val = R(0x9C);
    R(0x20) = 0x400;
    return r;
}
static ULONG Get(ULONG a, ULONG *v) { *v = 0; return Uic(1, a, v); }
static ULONG Set(ULONG a, ULONG v) { return Uic(2, a, &v); }

// All other processors wait here meanwhile, so that Windows' driver can not start a request or a command of its own in between.
static ULONG_PTR Work(ULONG_PTR ctx)
{
    LARGE_INTEGER f, a, b;
    UNREFERENCED_PARAMETER(ctx);
    if (InterlockedCompareExchange(&gOwner, 1, 0)) {
        for (ULONG i = 0; i < 40000 && !gDone; i++) KeStallExecutionProcessor(1);
        return 0;
    }
    a = KeQueryPerformanceCounter(&f);
    gStep = 1;                                          // something is open: try again later
    if (R(0x58) || R(0x78) || (R(0x30) & 0xF) != 0xF) goto out;
    gStep = 2;
    if (gLook) { if ((gErr = Get(0x15D4, &gBefore[3])) == 0) gStep = 3; goto out; }
    for (ULONG i = 0; i < 6; i++) if ((gErr = Get(kAttr[i], &gBefore[i])) != 0) goto out;
    gStep = 3;
    if (gDo) {
        ULONG g = gGear ? gGear : gBefore[0];
        gStep = 4;
        if (g < 4 || g > 5 || gBefore[2] != 2) goto out;
        if ((gErr = Set(0x1583, g)) || (gErr = Set(0x1568, g)) || (gErr = Set(0x1584, 1)) || (gErr = Set(0x1569, 1)) || (gErr = Set(0x156A, 2)) || (gErr = Set(0x15D4, gAdapt))) goto out;
        gStep = 5;
        R(0x20) = 0x10;                                 // forget an old "speed changed"
        if ((gErr = Set(0x1571, 0x11)) != 0) goto out;
        gStep = 6;
        if (!Until(0x20, 0x10, 0x10, 20000)) goto out;
        gPwr = (R(0x30) >> 8) & 7;                      // 1 = done
        R(0x20) = 0x10;
        gStep = gPwr == 1 ? 7 : 8;
    }
    for (ULONG i = 0; i < 6; i++) if ((gErr = Get(kAttr[i], &gAfter[i])) != 0) break;
out:
    gHcs = R(0x30);
    b = KeQueryPerformanceCounter(NULL);
    gHeld = (ULONG)((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
    InterlockedExchange(&gDone, 1);
    return 0;
}

static void Out(HANDLE k, PCWSTR n, PVOID v, ULONG len)
{
    UNICODE_STRING s; RtlInitUnicodeString(&s, n);
    ZwSetValueKey(k, &s, 0, len == 4 ? REG_DWORD : REG_BINARY, v, len);
}
static ULONG In(HANDLE k, PCWSTR n, ULONG def)
{
    UNICODE_STRING s; UCHAR b[64]; ULONG l; PKEY_VALUE_PARTIAL_INFORMATION p = (PVOID)b;
    RtlInitUnicodeString(&s, n);
    return NT_SUCCESS(ZwQueryValueKey(k, &s, KeyValuePartialInformation, p, sizeof(b), &l)) && p->Type == REG_DWORD ? *(ULONG *)p->Data : def;
}
// Runs Work once with nothing open; tries for a while
static ULONG Once(BOOLEAN look, ULONG act)
{
    LARGE_INTEGER w; w.QuadPart = -10000;
    for (ULONG t = 0; t < 1000; t++) {
        gLook = look; gDo = act; gOwner = gDone = 0; gStep = 0; gErr = 0;
        KeIpiGenericCall(Work, 0);
        if (gStep != 1) break;
        KeDelayExecutionThread(KernelMode, FALSE, &w);
    }
    return gStep;
}
static void Report(ULONG state)
{
    Out(gKey, L"Before", gBefore, sizeof(gBefore)); Out(gKey, L"After", gAfter, sizeof(gAfter));
    Out(gKey, L"Step", &gStep, 4); Out(gKey, L"Err", &gErr, 4); Out(gKey, L"UsHeld", &gHeld, 4); Out(gKey, L"Hcs", &gHcs, 4); Out(gKey, L"Pwr", &gPwr, 4);
    Out(gKey, L"Trained", &gTrained, 4); Out(gKey, L"State", &state, 4);
}
// The link may be asleep when nothing has been read for long: a request that is just over proves that it is awake.
static BOOLEAN JustUsed(void)
{
    LARGE_INTEGER w; w.QuadPart = -5000;
    for (ULONG t = 0; t < 3000; t++) {
        if (R(0x58)) { for (ULONG i = 0; i < 2000; i++) { if (!R(0x58)) return TRUE; KeStallExecutionProcessor(1); } return TRUE; }
        if (KeWaitForSingleObject(&gStop, Executive, KernelMode, FALSE, &w) == STATUS_SUCCESS) return FALSE;
    }
    return FALSE;
}
static VOID Worker(PVOID ctx)
{
    LARGE_INTEGER w; ULONG state = 0, now, bad = 0;
    UNREFERENCED_PARAMETER(ctx);
    w.QuadPart = -100000;
    while (KeWaitForSingleObject(&gStop, Executive, KernelMode, FALSE, &w) != STATUS_SUCCESS) {
        w.QuadPart = -20000000;
        if (!In(gKey, L"On", 1)) {
            if (In(gKey, L"Do", 0)) { ULONG z = 0; Out(gKey, L"Do", &z, 4); gGear = In(gKey, L"Gear", 0); gAdapt = In(gKey, L"Adapt", 1); if (JustUsed()) Once(FALSE, 1); Report(5); state = 0; }
            continue;
        }
        if (bad >= 5) continue;                         // it does not work here: leave it alone
        if (Once(TRUE, 0) != 3) continue;
        if (gBefore[3] == 1) { if (state != 1) Report(state = 1); continue; }
        if (!JustUsed()) continue;
        gGear = 0; gAdapt = 1;
        now = Once(FALSE, 1);
        if (now == 7) { gTrained++; now = 1; }
        else if (now == 4 && !gErr) { now = 3; bad = 5; }
        else if (now == 1) now = 2;
        else { now = 4; bad++; }
        Report(state = now);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static VOID Unload(PDRIVER_OBJECT d)
{
    UNREFERENCED_PARAMETER(d);
    KeSetEvent(&gStop, 0, FALSE);
    if (gThread) { KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL); ObDereferenceObject(gThread); }
    if (gU) MmUnmapIoSpace((PVOID)gU, 0x1000);
    ZwClose(gKey);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    OBJECT_ATTRIBUTES oa; PHYSICAL_ADDRESS pa; HANDLE t; NTSTATUS st = STATUS_INSUFFICIENT_RESOURCES;
    InitializeObjectAttributes(&oa, reg, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&gKey, KEY_ALL_ACCESS, &oa))) return STATUS_UNSUCCESSFUL;
    KeInitializeEvent(&gStop, NotificationEvent, FALSE);
    pa.QuadPart = 0x1D84000;
    gU = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    if (gU) st = PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
    if (!NT_SUCCESS(st)) { if (gU) MmUnmapIoSpace((PVOID)gU, 0x1000); ZwClose(gKey); return st; }
    ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &gThread, NULL);
    ZwClose(t);
    d->DriverUnload = Unload;
    return STATUS_SUCCESS;
}
void *volatile NxRelocAnchor = (void *)DriverEntry;
