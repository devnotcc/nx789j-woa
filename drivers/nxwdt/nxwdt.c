// NX789J crash/hang recovery.
//  1. Bugcheck callback: after Windows has written the crash dump, reset the SoC with PSCI SYSTEM_RESET
//     (fallback SYSTEM_RESET2 warm) instead of trusting the HAL/EFI reboot path, which freezes on this phone.
//  2. Gunyah virtual watchdog (SMC 0x8600000x, same calls Android's gh_virt_wdt uses): armed with BiteMs, petted by a
//     system thread only while a queued work item keeps completing -> a hard hang (or a reboot path that never
//     resets) ends in a bite. A bite lands in ZTE crash-dump mode; the PC watcher (tools/win/dumpwatch.ps1) resets it.
//  3. TestCrash=1 (re-read every 5 s) -> value deleted + key flushed, then KeBugCheckEx(MANUALLY_INITIATED_CRASH).
//     TestHang=1 -> value deleted + flushed, then petting stops (simulates a hard hang for the watchdog test).
//  4. Stopping=1 (set by the nxstop service when Windows tells services to end): a shutdown or restart that is not through
//     StopMs later (600000, 0 = never; 75000 before 1.4, little for a large Windows update) becomes a bugcheck 0x4E585354, so the phone restarts instead of showing "Restarting" for ever.
// Parameters (Services\nxwdt\Parameters, REG_DWORD): Reset (1), ResetDelayMs (3000), ResetKind (0 = RESET then
// RESET2, 1 = RESET2 first), Wdt (1), BiteMs (60000, max 65000), PetMs (10000). Out: Pets, WdtSet*, WdtStatus, Ver.
#include <ntddk.h>

#include "bb.h"                             // 0xD000: 1 us of the last pet, 2 pets, 3 not petted (work item late), 4 us of the last round, 5 step, 6 us the work item ran
#define NXWDT_VER 0x00010004
#define BUG_SHUTDOWN_STUCK 0x4E585354       // 'NXST'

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

#define GH_WDT_CONTROL 0x86000005
#define GH_WDT_STATUS 0x86000006
#define GH_WDT_PING 0x86000007
#define GH_WDT_SET_TIME 0x86000008
#define PSCI_SYSTEM_RESET 0x84000009
#define PSCI_SYSTEM_RESET2 0xC4000012

static KBUGCHECK_CALLBACK_RECORD gBcRec;
static PDEVICE_OBJECT gDevFirst, gDevLast;
static KEVENT gWake;
static ULONG gLastMs = 15000;
static ULONG gReset = 1, gResetDelayMs = 3000, gResetKind = 0, gWdt = 1, gBiteMs = 60000, gPetMs = 10000, gStopMs = 600000;
static volatile LONG gStop, gHang, gWorkDone = 1;
static WORK_QUEUE_ITEM gWork;
static PKTHREAD gThread;
static UNICODE_STRING gRegPath;
static WCHAR gRegBuf[260];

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

static HANDLE OpenParams(void)
{
    WCHAR p[300];
    UNICODE_STRING s;
    OBJECT_ATTRIBUTES oa;
    HANDLE h = NULL;
    ULONG disp;
    RtlZeroMemory(p, sizeof(p));
    RtlCopyMemory(p, gRegPath.Buffer, gRegPath.Length);
    RtlCopyMemory((PUCHAR)p + gRegPath.Length, L"\\Parameters", 22);
    RtlInitUnicodeString(&s, p);
    InitializeObjectAttributes(&oa, &s, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateKey(&h, KEY_ALL_ACCESS, &oa, 0, NULL, 0, &disp)))
        return NULL;
    return h;
}

// Takes a "test" flag: returns TRUE once, after deleting it and flushing the hive so it cannot fire again next boot.
static BOOLEAN TakeFlag(HANDLE h, PCWSTR n)
{
    ULONG v = 0;
    UNICODE_STRING s;
    if (!RegGet(h, n, &v) || v != 1)
        return FALSE;
    RtlInitUnicodeString(&s, n);
    ZwDeleteValueKey(h, &s);
    return NT_SUCCESS(ZwFlushKey(h));
}

static void DoReset(void)
{
    if (gResetKind == 1) {
        Smc(PSCI_SYSTEM_RESET2, 0, 0, 0);
        Smc(PSCI_SYSTEM_RESET, 0, 0, 0);
    } else {
        Smc(PSCI_SYSTEM_RESET, 0, 0, 0);
        Smc(PSCI_SYSTEM_RESET2, 0, 0, 0);
    }
}

static VOID BugCheckCb(PVOID Buffer, ULONG Length)
{
    UNREFERENCED_PARAMETER(Buffer);
    UNREFERENCED_PARAMETER(Length);
    if (!gReset)
        return; // HAL reboot path, watchdog (if armed) still bites
    if (gWdt)
        Smc(GH_WDT_PING, 0, 0, 0); // fresh BiteMs budget in case the reset below does not take
    for (ULONG i = 0; i < gResetDelayMs; i += 10)
        KeStallExecutionProcessor(10000);
    DoReset();
}

static VOID WorkRoutine(PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Ctx);
    InterlockedExchange(&gWorkDone, 1);
    BbSet(6, BbUs());
}

// Windows tells drivers twice that it goes down: before and after the file systems are written out. After the second time only
// the devices are switched off, and one that never answers (the USB function driver with the cable in) used to hold the phone
// for five minutes. LastMs later the phone restarts anyway; nothing on the disk is open by then.
static volatile LONGLONG gStopAt, gLastAt;
static NTSTATUS Down(PDEVICE_OBJECT Dev, PIRP Irp)
{
    LONGLONG now = (LONGLONG)KeQueryUnbiasedInterruptTime();
    if (IoGetCurrentIrpStackLocation(Irp)->MajorFunction == IRP_MJ_SHUTDOWN) {
        if (Dev == gDevFirst && gStopMs && !gStopAt) gStopAt = now + (LONGLONG)gStopMs * 10000;
        if (Dev == gDevLast && gLastMs) gLastAt = now + (LONGLONG)gLastMs * 10000;
        KeSetEvent(&gWake, 0, FALSE);
    }
    Irp->IoStatus.Status = STATUS_SUCCESS; Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static VOID PetThread(PVOID Ctx)
{
    UNREFERENCED_PARAMETER(Ctx);
    ULONG pets = 0, n = 0, late = 0;
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)5000 * 10000; // 5 s
    while (!gStop) {
        KeWaitForSingleObject(&gWake, Executive, KernelMode, FALSE, &d);
        if (gStop)
            break;
        if (gLastAt) {                          // no registry any more: only wait, then restart
            LARGE_INTEGER s;
            s.QuadPart = -5000000;
            if (gWdt) Smc(GH_WDT_PING, 0, 0, 0);
            while ((LONGLONG)KeQueryUnbiasedInterruptTime() < gLastAt) KeDelayExecutionThread(KernelMode, FALSE, &s);
            DoReset();
        }
        BbSet(4, BbUs()); BbSet(5, 1);
        HANDLE h = gStopAt ? NULL : OpenParams();
        BbSet(5, 2);
        if (h) {
            if (TakeFlag(h, L"TestHang")) {
                InterlockedExchange(&gHang, 1); // stop petting: watchdog must bite within BiteMs
            }
            if (!gStopAt && gStopMs && TakeFlag(h, L"Stopping"))
                gStopAt = (LONGLONG)KeQueryUnbiasedInterruptTime() + (LONGLONG)gStopMs * 10000;
            if (TakeFlag(h, L"TestCrash")) {
                ZwClose(h);
                KeBugCheckEx(MANUALLY_INITIATED_CRASH, 0x4E58, 0, 0, 0);
            }
        }
        if (gStopAt && (LONGLONG)KeQueryUnbiasedInterruptTime() > gStopAt)
            KeBugCheckEx(BUG_SHUTDOWN_STUCK, gStopMs, 0, 0, 0);
        // pet every PetMs, only if the previous heartbeat work item ran (system worker pool alive)
        n += 5000;
        if (gWdt && !gHang && n >= gPetMs) {
            n = 0;
            if (InterlockedExchange(&gWorkDone, 0)) {
                Smc(GH_WDT_PING, 0, 0, 0);
                pets++; BbSet(1, BbUs()); BbSet(2, pets);
                ExInitializeWorkItem(&gWork, WorkRoutine, NULL);
                ExQueueWorkItem(&gWork, DelayedWorkQueue);
            } else { late++; BbSet(3, late); }
            BbSet(5, 3);
            if (h && (pets & 7) == 1) {
                RegSet(h, L"Pets", pets);
                RegSet(h, L"WdtStatus", (ULONG)Smc(GH_WDT_STATUS, 0, 0, 0));
            }
        }
        if (h)
            ZwClose(h);
        BbSet(5, 4);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID Unload(PDRIVER_OBJECT D)
{
    UNREFERENCED_PARAMETER(D);
    InterlockedExchange(&gStop, 1);
    if (gThread) {
        KeSetEvent(&gWake, 0, FALSE);
        KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(gThread);
    }
    if (gDevFirst) { IoUnregisterShutdownNotification(gDevFirst); IoDeleteDevice(gDevFirst); }
    if (gDevLast) { IoUnregisterShutdownNotification(gDevLast); IoDeleteDevice(gDevLast); }
    if (gWdt)
        Smc(GH_WDT_CONTROL, 2, 0, 0);
    KeDeregisterBugCheckCallback(&gBcRec);
    BbClose(0x1000);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT D, PUNICODE_STRING Reg)
{
    HANDLE h, th;
    gRegPath.Buffer = gRegBuf;
    gRegPath.MaximumLength = sizeof(gRegBuf) - 32;
    RtlCopyUnicodeString(&gRegPath, Reg);
    D->DriverUnload = Unload;
    KeInitializeEvent(&gWake, SynchronizationEvent, FALSE);
    BbOpen(0xD000, 0x1000, 0x3342584E);
    BbSet(7, BbUs());
    D->MajorFunction[IRP_MJ_SHUTDOWN] = Down;
    if (NT_SUCCESS(IoCreateDevice(D, 0, NULL, FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, FALSE, &gDevFirst))
        && !NT_SUCCESS(IoRegisterShutdownNotification(gDevFirst))) { IoDeleteDevice(gDevFirst); gDevFirst = NULL; }
    if (NT_SUCCESS(IoCreateDevice(D, 0, NULL, FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, FALSE, &gDevLast))
        && !NT_SUCCESS(IoRegisterLastChanceShutdownNotification(gDevLast))) { IoDeleteDevice(gDevLast); gDevLast = NULL; }

    h = OpenParams();
    if (h) {
        RegGet(h, L"Reset", &gReset);
        RegGet(h, L"ResetDelayMs", &gResetDelayMs);
        RegGet(h, L"ResetKind", &gResetKind);
        RegGet(h, L"Wdt", &gWdt);
        RegGet(h, L"BiteMs", &gBiteMs);
        RegGet(h, L"PetMs", &gPetMs);
        RegGet(h, L"StopMs", &gStopMs);
        RegGet(h, L"LastMs", &gLastMs);        // 0: do not force a restart after the disks are written out
        if (gLastMs && gLastMs < 8000)
            gLastMs = 8000;
        if (gStopMs && gStopMs < 30000)
            gStopMs = 30000;
        TakeFlag(h, L"Stopping");              // left from the last shutdown
        if (gResetDelayMs > 30000)
            gResetDelayMs = 30000;
        if (gBiteMs < 20000)
            gBiteMs = 20000;
        if (gBiteMs > 65000)
            gBiteMs = 65000;
        if (gPetMs < 5000 || gPetMs * 2 > gBiteMs)
            gPetMs = gBiteMs / 4;
        RegSet(h, L"Ver", NXWDT_VER);
    }

    KeInitializeCallbackRecord(&gBcRec);
    KeRegisterBugCheckCallback(&gBcRec, BugCheckCb, NULL, 0, (PUCHAR)"nxwdt");

    if (gWdt) {
        ULONG bark = gBiteMs - 5000;
        LONGLONG r1 = Smc(GH_WDT_SET_TIME, bark, 0xffff, 0);
        LONGLONG r2 = Smc(GH_WDT_SET_TIME, 0xffff, gBiteMs, 0);
        Smc(GH_WDT_PING, 0, 0, 0);
        LONGLONG r3 = Smc(GH_WDT_CONTROL, 3, 0, 0);
        if (h) {
            RegSet(h, L"WdtSetBark", (ULONG)r1);
            RegSet(h, L"WdtSetBite", (ULONG)r2);
            RegSet(h, L"WdtEnable", (ULONG)r3);
            RegSet(h, L"WdtStatus", (ULONG)Smc(GH_WDT_STATUS, 0, 0, 0));
        }
    }
    if (h)
        ZwClose(h);

    if (NT_SUCCESS(PsCreateSystemThread(&th, THREAD_ALL_ACCESS, NULL, NULL, NULL, PetThread, NULL))) {
        ObReferenceObjectByHandle(th, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&gThread, NULL);
        ZwClose(th);
    }
    return STATUS_SUCCESS;
}
void *volatile NxRelocAnchor = (void *)DriverEntry;
