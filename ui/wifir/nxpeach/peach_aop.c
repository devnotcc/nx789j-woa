// Passes the Wi-Fi chip's voltage requests to the power processor, as Android's cnss2 does (AopVotes: 0 = off, 1 = only work them out, 2 = send).
// Same mailbox as nxgpu's ACD message (one short message at a time; the processor clears the length word when it has taken it).
#include "nxpeach.h"
#include "peach_volt.h"

#define AOP_UP 0x0000FFFFUL
typedef struct { volatile ULONG *Box, *Bell; } AOP_MAP;

static ULONG Box(const AOP_MAP *m, ULONG Off) { return READ_REGISTER_ULONG(m->Box + Off / 4); }
static VOID SetBox(const AOP_MAP *m, ULONG Off, ULONG V) { WRITE_REGISTER_ULONG(m->Box + Off / 4, V); }

static VOID Nap(LONG Us) { LARGE_INTEGER d; d.QuadPart = -10LL * Us; (void)KeDelayExecutionThread(KernelMode, FALSE, &d); }

static BOOLEAN Ring(const AOP_MAP *m, ULONG Off, ULONG Want)
{
    ULONG i;
    KeMemoryBarrier();
    WRITE_REGISTER_ULONG(m->Bell, 0);                                         // to client 0 (AOP), signal 0
    for (i = 0; i < 200; i++) { if (Box(m, Off) == Want) return TRUE; Nap(1000); }
    return Box(m, Off) == Want;
}

static ULONG Tell(const AOP_MAP *m, const char *Text)                         // 0 = taken
{
    ULONG buf[VoltText / 4] = { 0 }, at, size, i;
    if (Box(m, 0) != 0x4D41494C || Box(m, 4) != 1) return 1;
    size = Box(m, 0x34); at = Box(m, 0x38);
    if (size < sizeof(buf) + 4 || (at & 3) || at < 0x3C || at > 0x400 || size > 0x400 || at + size > 0x400) return 2;
    if (Box(m, 0x24) != AOP_UP || Box(m, 0x28) != AOP_UP || Box(m, 0x2C) != AOP_UP || Box(m, 0x30) != AOP_UP) {      // nobody has opened it yet
        SetBox(m, 0x10, Box(m, 0x0C));
        SetBox(m, 0x24, AOP_UP);
        if (!Ring(m, 0x28, AOP_UP)) return 3;
        SetBox(m, 0x2C, AOP_UP);
        if (!Ring(m, 0x14, AOP_UP)) return 4;
        SetBox(m, 0x18, AOP_UP);
        if (!Ring(m, 0x30, AOP_UP)) return 5;
    }
    for (i = 0; i < 40 && Box(m, at); i++) Nap(5000);                         // another driver's message is under way
    if (Box(m, at)) return 6;
    for (i = 0; Text[i] && i < sizeof(buf) - 1; i++) ((char *)buf)[i] = Text[i];
    for (i = 0; i < RTL_NUMBER_OF(buf); i++) SetBox(m, at + 4 + 4 * i, buf[i]);
    KeMemoryBarrier();
    SetBox(m, at, sizeof(buf));
    (void)Box(m, at);
    if (!Ring(m, at, 0)) { SetBox(m, at, 0); return 7; }
    return 0;
}

static VOID SetDword(WDFKEY Key, PCWSTR Name, ULONG Value)
{
    UNICODE_STRING n; RtlInitUnicodeString(&n, Name); (void)WdfRegistryAssignULong(Key, &n, Value);
}

static ULONG GetDword(WDFKEY Key, PCWSTR Name)
{
    UNICODE_STRING n; ULONG v = 0; RtlInitUnicodeString(&n, Name);
    return NT_SUCCESS(WdfRegistryQueryULong(Key, &n, &v)) ? v : 0;
}

// AopState: 0 sent, 1-7 mailbox error (AopFailedAt = message number), 100 off, 101 the phone went down while this ran last time, 102 nothing usable,
// 103 worked out only, 104 no mapping, 105 a request is above Android's limit (nothing sent)
VOID
PeachAopVotes(WDFKEY Key, const UCHAR *Request, ULONG Size)
{
    static LONG done;
    ULONG mode = GetDword(Key, L"AopVotes"), state = 0, sent = 0, i;
    PHYSICAL_ADDRESS pa;
    UNICODE_STRING name;
    VOLT_PLAN plan;
    AOP_MAP m;
    char text[VoltText];

    if (!mode) { SetDword(Key, L"AopState", 100); return; }
    if (InterlockedCompareExchange(&done, 1, 0)) return;                      // the values stay in the power processor; once per start is enough
    if (!VoltParse(Request, Size, &plan)) { SetDword(Key, L"AopState", 102); return; }
    RtlInitUnicodeString(&name, L"AopPlan");
    (void)WdfRegistryAssignValue(Key, &name, REG_BINARY, sizeof(plan), &plan);
    if (plan.Refused) { SetDword(Key, L"AopState", 105); return; }
    if (mode != 2) { SetDword(Key, L"AopState", 103); return; }
    if (GetDword(Key, L"AopTry")) { SetDword(Key, L"AopState", 101); return; }
    SetDword(Key, L"AopTry", 1);
    if (!NT_SUCCESS(ZwFlushKey(WdfRegistryWdmGetHandle(Key)))) { SetDword(Key, L"AopTry", 0); SetDword(Key, L"AopState", 106); return; }

    pa.QuadPart = 0x0C300000; m.Box = MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = 0x0040600C; m.Bell = MmMapIoSpaceEx(pa, sizeof(ULONG), PAGE_READWRITE | PAGE_NOCACHE);
    if (!m.Box || !m.Bell) state = 104;
    for (i = 0; !state && i < RTL_NUMBER_OF(VoltInit); i++, sent++) state = Tell(&m, VoltInit[i]);
    for (i = 0; !state && i < VoltRails; i++) {
        ULONG r = i;
        if (plan.Up[r]) { VoltMessage(text, r, TRUE, plan.Up[r]); state = Tell(&m, text); sent++; }
        if (!state && plan.Down[r]) { VoltMessage(text, r, FALSE, plan.Down[r]); state = Tell(&m, text); sent++; }
    }
    if (m.Bell) MmUnmapIoSpace((PVOID)m.Bell, sizeof(ULONG));
    if (m.Box) MmUnmapIoSpace((PVOID)m.Box, PAGE_SIZE);
    SetDword(Key, L"AopSent", sent);
    SetDword(Key, L"AopState", state);
    SetDword(Key, L"AopTry", 0);
    (void)ZwFlushKey(WdfRegistryWdmGetHandle(Key));
}
