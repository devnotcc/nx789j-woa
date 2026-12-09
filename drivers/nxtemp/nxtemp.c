// NX789J temperature readout + fan experiment for Windows.
//  - TSENS v2 (DT tsens0..3: TM bases 0xC228000.., Sn_STATUS at +0xA0+4n, 12-bit signed deci-C, bit21 valid)
//  - fan: TLMM GPIO210 = enable, GPIO183 = tach (DT qcom,fan@ef00). PWM comes from the PMIC and is NOT touched.
// Service key values (in, all optional): FanEnable 0 = off, 1 = on, 2 = auto (default); FanOnC10 / FanOffC10 = auto
// thresholds in 0.1 C (defaults 650 / 550); auto also runs the fan while the battery (nxbatt BattTemp) is >= BattOnC10
// until <= BattOffC10 (defaults 400 / 360). Out: MaxC10, Zone0C10..Zone3C10, FanOn, TachHz, Updates, pin readbacks.
// The fan only has full speed: its PWM pin (PMIC, active low) is set low by the boot app (UsbHost).
#include <ntddk.h>

#define TLMM_BASE   0x0F100000ULL
#define GPIO_EN     210
#define GPIO_TACH   183

static const ULONG kTmBase[4] = { 0x0C228000, 0x0C229000, 0x0C22A000, 0x0C22B000 };
static const ULONG kCount[4]  = { 15, 7, 16, 9 };

static volatile UCHAR *gTm[4];
static volatile UCHAR *gEn, *gTach;
static KEVENT gStop;
static PVOID gThread;
static UNICODE_STRING gKey;
static WCHAR gKeyBuf[256];

#define RD(p, off)     (*(volatile ULONG *)((p) + (off)))
#define WR(p, off, v)  (*(volatile ULONG *)((p) + (off)) = (v))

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

static void FanSet(BOOLEAN on)
{
    // CFG: pull none, function 0 (gpio), 8 mA, output enable (bit 9). IN_OUT bit 1 = output level.
    WR(gEn, 4, on ? 2 : 0);
    // bit 12 = claim the egpio pin for the application CPU (bit 11 reads 1: egpio capable); without it nothing drives the pad
    WR(gEn, 0, (1u << 12) | (1u << 9) | (3u << 6));
    WR(gEn, 4, on ? 2 : 0);
}

// count tach rising edges for 100 ms
static ULONG TachHz(void)
{
    LARGE_INTEGER f, t0, t;
    ULONG edges = 0, last, now;
    WR(gTach, 0, (1u << 12) | 3u /* egpio claim, pull-up */);
    t0 = KeQueryPerformanceCounter(&f);
    last = RD(gTach, 4) & 1;
    do {
        KeStallExecutionProcessor(20);
        now = RD(gTach, 4) & 1;
        if (now && !last) edges++;
        last = now;
        t = KeQueryPerformanceCounter(NULL);
    } while ((t.QuadPart - t0.QuadPart) < f.QuadPart / 10);
    return edges * 10;
}

// SoC rule with hysteresis; max < 0 = no valid sensor, cool to be safe
static BOOLEAN socHot(LONG max, ULONG onC, ULONG offC, BOOLEAN *st)
{
    if (max < 0 || max >= (LONG)onC) *st = TRUE;
    else if (max <= (LONG)offC) *st = FALSE;
    return *st;
}

// battery temperature (0.01 C) from the nxbatt driver's published values
static BOOLEAN BattTemp(ULONG *v)
{
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    BOOLEAN ok;
    ULONG rounds = 0;
    RtlInitUnicodeString(&n, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\nxbatt\\Parameters");
    InitializeObjectAttributes(&oa, &n, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) return FALSE;
    ok = RegGet(h, L"BattTemp", v) && RegGet(h, L"Rounds", &rounds) && rounds > 0 && *v < 10000;
    ZwClose(h);
    return ok;
}


// NOTE 2026-12-08: never read GICD/GICR or sweep TLMM INTR regs from here - it crashed the phone to dump mode.
static void Worker(PVOID ctx)
{
    ULONG updates = 0, z, i, lastTach = 0;
    BOOLEAN on = FALSE, socOn = FALSE, battHot = FALSE;
    UNREFERENCED_PARAMETER(ctx);
    for (;;) {
        HANDLE h;
        OBJECT_ATTRIBUTES oa;
        LARGE_INTEGER wait;
        LONG max = -1000;
        InitializeObjectAttributes(&oa, &gKey, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (NT_SUCCESS(ZwOpenKey(&h, KEY_ALL_ACCESS, &oa))) {
            ULONG fan;
            static const PCWSTR names[4] = { L"Zone0C10", L"Zone1C10", L"Zone2C10", L"Zone3C10" };
            for (z = 0; z < 4; z++) {
                LONG zmax = -1000;
                if (!gTm[z]) continue;
                for (i = 0; i < kCount[z]; i++) {
                    ULONG v = RD(gTm[z], 0xA0 + 4 * i);
                    LONG c = (LONG)(v & 0xFFF);
                    if (!(v & (1u << 21))) continue;
                    if (c & 0x800) c -= 0x1000;
                    if (c > zmax) zmax = c;
                }
                RegSet(h, names[z], (ULONG)zmax);
                if (zmax > max) max = zmax;
            }
            RegSet(h, L"MaxC10", (ULONG)max);
            if (gEn && gTach) {
                ULONG onC = 650, offC = 550;
                fan = 2;
                RegGet(h, L"FanEnable", &fan);
                RegGet(h, L"FanOnC10", &onC);
                RegGet(h, L"FanOffC10", &offC);
                if (fan != 2) on = fan != 0;
                else on = socHot(max, onC, offC, &socOn);
                if (fan == 2) {
                    // battery trigger: the charger throttles (JEITA) when the pack gets warm, so cool it too.
                    // nxbatt publishes BattTemp in 0.01 C; hysteresis BattOnC10 / BattOffC10 (defaults 400 / 360).
                    ULONG bOn = 400, bOff = 360, bt;
                    RegGet(h, L"BattOnC10", &bOn);
                    RegGet(h, L"BattOffC10", &bOff);
                    if (BattTemp(&bt)) {
                        RegSet(h, L"BattC10", bt / 10);
                        if (bt / 10 >= bOn) battHot = TRUE;
                        else if (bt / 10 <= bOff) battHot = FALSE;
                    } else battHot = FALSE;
                    RegSet(h, L"BattHot", battHot);
                    if (battHot) on = TRUE;
                }
                FanSet(on);
                RegSet(h, L"FanOn", on);
                // tach count busy-spins 100 ms: only every 10th update (30 s), else keep the last value
                if (!on) lastTach = 0;
                else if (lastTach == 0 || updates % 10 == 0) lastTach = TachHz();
                RegSet(h, L"TachHz", lastTach);
                RegSet(h, L"EnCfg", RD(gEn, 0));   // readback: did TLMM take our writes?
                RegSet(h, L"EnIo", RD(gEn, 4));
                RegSet(h, L"TachCfg", RD(gTach, 0));
                RegSet(h, L"TachIo", RD(gTach, 4));
            }
            RegSet(h, L"Updates", ++updates);
            ZwClose(h);
        }
        wait.QuadPart = -30000000LL; // 3 s
        if (KeWaitForSingleObject(&gStop, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS) break;
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static volatile UCHAR *Map(ULONGLONG pa)
{
    PHYSICAL_ADDRESS a;
    a.QuadPart = (LONGLONG)pa;
    return MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
}

static void Unload(PDRIVER_OBJECT d)
{
    ULONG z;
    UNREFERENCED_PARAMETER(d);
    KeSetEvent(&gStop, 0, FALSE);
    if (gThread) {
        KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(gThread);
    }
    if (gEn) FanSet(FALSE);
    for (z = 0; z < 4; z++) if (gTm[z]) MmUnmapIoSpace((PVOID)gTm[z], 0x1000);
    if (gEn) MmUnmapIoSpace((PVOID)gEn, 0x1000);
    if (gTach) MmUnmapIoSpace((PVOID)gTach, 0x1000);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    HANDLE t;
    ULONG z;
    NTSTATUS st;
    d->DriverUnload = Unload;
    gKey.Buffer = gKeyBuf;
    gKey.MaximumLength = sizeof(gKeyBuf);
    RtlCopyUnicodeString(&gKey, reg);
    for (z = 0; z < 4; z++) gTm[z] = Map(kTmBase[z]);
    gEn = Map(TLMM_BASE + 0x1000ULL * GPIO_EN);
    gTach = Map(TLMM_BASE + 0x1000ULL * GPIO_TACH);
    KeInitializeEvent(&gStop, NotificationEvent, FALSE);
    st = PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
    if (NT_SUCCESS(st)) {
        ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &gThread, NULL);
        ZwClose(t);
    }
    return st;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
