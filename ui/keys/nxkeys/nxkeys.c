// nxkeys.sys - NX789J power / volume keys for Windows (KMDF + VHF HID).
// Reads the key state with READ-ONLY SPMI observer reads, the same transport
// as routeb/selector/EarlyKeys.c (MiCode piano-w-oss 45fb9bd6 / Linux
// drivers/spmi/spmi-pmic-arb.c v7: observer channel = OBS + 0x8000*EE + 0x20*APID,
// cmd = (OP_EXT_READL=1)<<27 | (addr&0xFF)<<4 | (bc=0); STATUS +0x08 (bit0 done,
// bits1..3 fail/denied/dropped); RDATA0 +0x18).
// Keys (stock DT dtbo_01.dts + Linux pm8941-pwrkey.c gen3 bits):
//   PMK8550 PON_HLOS (PPID 0x013) RT_STS 0x1310: bit7 KPDPWR (power), bit6 RESIN (vol-)
//   PM8550 GPIO6   (PPID 0x18D) STATUS 0x8D10: bit0 level, pull-up, active low (vol+)
// No PMIC write command, no IRQ setup, no arbiter init.
#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

#define TAG 'yKxN'
#define ARB_CORE 0x0C400000ULL
#define ARB_CFG  0x0C42D000ULL
#define ARB_OBS  0x0C440000ULL
#define PARAMS L"nxkeys\\Parameters"

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD KeysAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE KeysPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE KeysRelease;
EVT_WDF_DEVICE_D0_ENTRY KeysD0Entry;
EVT_WDF_DEVICE_D0_EXIT KeysD0Exit;
EVT_WDF_TIMER KeysTimer;

typedef struct {
    WDFDEVICE Device;
    WDFTIMER Timer;
    VHFHANDLE Vhf;
    BOOLEAN VhfStarted;
    volatile BOOLEAN Running;
    volatile ULONG *Core, *Cfg, *Obs;
    USHORT PonApid, GpioApid;
    UCHAR Stable, Pending, PendingCount;
    ULONG ReadFails, Polls, PressPower, PressUp, PressDown, ReportFails;
    ULONG PollMs;
} KEYS_DEV;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(KEYS_DEV, KeysGet)

#define K_POWER 1
#define K_UP    2
#define K_DOWN  4

static UCHAR gDesc[] = {
    0x05, 0x01, 0x09, 0x80, 0xA1, 0x01,     // Generic Desktop / System Control / App
    0x85, 0x01,                             //  Report ID 1
    0x09, 0x81,                             //  System Power Down
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
    0x75, 0x07, 0x95, 0x01, 0x81, 0x03,
    0xC0,
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01,     // Consumer / Consumer Control / App
    0x85, 0x02,                             //  Report ID 2
    0x09, 0xE9, 0x09, 0xEA,                 //  Volume Increment, Volume Decrement
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02,
    0x75, 0x06, 0x95, 0x01, 0x81, 0x03,
    0xC0,
};

static VOID RegDw(PCWSTR Name, ULONG v)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, Name, REG_DWORD, &v, sizeof(v));
}

static VOID RegFlush(void)
{
    UNICODE_STRING p; OBJECT_ATTRIBUTES oa; HANDLE h;
    RtlInitUnicodeString(&p, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\nxkeys\\Parameters");
    InitializeObjectAttributes(&oa, &p, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_WRITE, &oa))) { (void)ZwFlushKey(h); ZwClose(h); }
}

static ULONG RegRd(PCWSTR Name, ULONG Def)
{
    RTL_QUERY_REGISTRY_TABLE q[2];
    ULONG v = Def, d = Def;
    RtlZeroMemory(q, sizeof(q));
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)Name;
    q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD;
    q[0].DefaultData = &d;
    q[0].DefaultLength = sizeof(d);
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, PARAMS, q, NULL, NULL);
    return v;
}

static BOOLEAN ReadByte(KEYS_DEV *k, USHORT Apid, USHORT Addr, UCHAR *Val)
{
    volatile ULONG *ch;
    ULONG st, i;
    if (Apid >= 1024) return FALSE;
    ch = (volatile ULONG *)((volatile UCHAR *)k->Obs + 0x20UL * Apid);
    // Only asks the observer to perform a one-byte EXT_READL.
    WRITE_REGISTER_ULONG((PULONG)ch, (1UL << 27) | (((ULONG)Addr & 0xFFUL) << 4));
    for (i = 0; i < 2000; i++) {
        st = READ_REGISTER_ULONG((PULONG)(ch + 2));
        if (st & 1) {
            if (st & 0xE) return FALSE;
            *Val = (UCHAR)READ_REGISTER_ULONG((PULONG)(ch + 6));
            return TRUE;
        }
        KeStallExecutionProcessor(1);
    }
    return FALSE;
}

static BOOLEAN FindApid(KEYS_DEV *k, USHORT Ppid, ULONG Count, USHORT *Out)
{
    BOOLEAN found = FALSE;
    for (ULONG i = 0; i < Count; i++) {
        ULONG map = READ_REGISTER_ULONG((PULONG)&k->Core[(0x2000 / 4) + i]);
        if (!map || ((map >> 8) & 0xFFF) != Ppid) continue;
        if ((READ_REGISTER_ULONG((PULONG)&k->Cfg[i]) & 7) == 0) { *Out = (USHORT)i; found = TRUE; }
    }
    return found;
}

// Read-only diagnostic: dump DumpLen bytes at DumpOff of peripheral DumpPpid into REG_BINARY "Dump".
static VOID DumpPeripheral(KEYS_DEV *k, ULONG Count)
{
    ULONG ppid = RegRd(L"DumpPpid", 0), off = RegRd(L"DumpOff", 0), len = RegRd(L"DumpLen", 0x60);
    UCHAR buf[256];
    USHORT apid = 0xFFFF;
    ULONG owner = 0xFF, i;
    if (!ppid || ppid > 0xFFF || off > 0xFF || !len || off + len > 0x100) return;
    for (i = 0; i < Count; i++) {
        ULONG map = READ_REGISTER_ULONG((PULONG)&k->Core[(0x2000 / 4) + i]);
        if (map && ((map >> 8) & 0xFFF) == ppid) { apid = (USHORT)i; owner = READ_REGISTER_ULONG((PULONG)&k->Cfg[i]) & 7; }
    }
    RegDw(L"DumpApid", apid); RegDw(L"DumpOwner", owner);
    if (apid == 0xFFFF) return;
    for (i = 0; i < len; i++) if (!ReadByte(k, apid, (USHORT)(off + i), &buf[i])) buf[i] = 0xEE;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, L"Dump", REG_BINARY, buf, len);
}

// Owner-approved (2026-12-06) single PMIC write: BT_EN = PM8550VE SID5 GPIO3 (PPID 0x58A), DIG_OUT_SOURCE_CTL 0x44:
// 0x00 (Windows) -> 0x80 (Android value, drives the pin high). Nothing else is ever written. Param BtEnArm=1 enables it;
// BtEnStarting failsafe: a start that died inside this block disarms it for the next boot.
#define ARB_CHNLS 0x0C500000ULL
static VOID BtEnable(KEYS_DEV *k, ULONG Count)
{
    USHORT apid;
    UCHAR before = 0xEE, after = 0xEE;
    PHYSICAL_ADDRESS pa;
    volatile ULONG *ch;
    ULONG st = 0, i;
    if (!RegRd(L"BtEnArm", 0)) { RegDw(L"BtEnPhase", 1); return; }
    if (RegRd(L"BtEnStarting", 0)) { RegDw(L"BtEnArm", 0); RegDw(L"BtEnStarting", 0); RegDw(L"BtEnPhase", 2); RegFlush(); return; }
    if (!FindApid(k, 0x58A, Count, &apid)) { RegDw(L"BtEnPhase", 3); return; }
    if (!ReadByte(k, apid, 0x44, &before)) { RegDw(L"BtEnPhase", 4); return; }
    RegDw(L"BtEnBefore", before);
    if (before == 0x80) { RegDw(L"BtEnPhase", 5); RegDw(L"BtEnAfter", before); return; }
    if (before != 0x00) { RegDw(L"BtEnPhase", 6); return; }   // unexpected state: do not touch
    RegDw(L"BtEnStarting", 1); RegFlush();
    pa.QuadPart = ARB_CHNLS + 0x1000ULL * apid;
    ch = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!ch) { RegDw(L"BtEnStarting", 0); RegDw(L"BtEnPhase", 7); return; }
    WRITE_REGISTER_ULONG((PULONG)(ch + 4), 0x80);                       // WDATA0 (0x10)
    WRITE_REGISTER_ULONG((PULONG)ch, (0UL << 27) | (0x44UL << 4));       // CMD: EXT_WRITEL, 1 byte, addr 0x44
    for (i = 0; i < 2000; i++) { st = READ_REGISTER_ULONG((PULONG)(ch + 2)); if (st & 1) break; KeStallExecutionProcessor(5); }
    MmUnmapIoSpace((PVOID)ch, 0x1000);
    RegDw(L"BtEnWriteStatus", st);
    (void)ReadByte(k, apid, 0x44, &after);
    RegDw(L"BtEnAfter", after);
    RegDw(L"BtEnStarting", 0);
    RegDw(L"BtEnPhase", after == 0x80 ? 9 : 8);
    RegFlush();
}

static VOID Unmap(KEYS_DEV *k)
{
    if (k->Core) { MmUnmapIoSpace((PVOID)k->Core, 0x3000); k->Core = NULL; }
    if (k->Cfg)  { MmUnmapIoSpace((PVOID)k->Cfg, 0x1000);  k->Cfg = NULL; }
    if (k->Obs)  { MmUnmapIoSpace((PVOID)k->Obs, 0x8000);  k->Obs = NULL; }
}

static VOID Submit(KEYS_DEV *k, UCHAR id, UCHAR bits)
{
    UCHAR buf[2] = { id, bits };
    HID_XFER_PACKET p;
    p.reportBuffer = buf;
    p.reportBufferLen = sizeof(buf);
    p.reportId = id;
    if (!k->VhfStarted || !NT_SUCCESS(VhfReadReportSubmit(k->Vhf, &p))) k->ReportFails++;
}

static VOID Poll(KEYS_DEV *k)
{
    UCHAR pon, gpio, now, changed;
    k->Polls++;
    if ((k->Polls % 50) == 1) {
        RegDw(L"Polls", k->Polls); RegDw(L"ReadFails", k->ReadFails);
        RegDw(L"PressPower", k->PressPower); RegDw(L"PressUp", k->PressUp);
        RegDw(L"PressDown", k->PressDown); RegDw(L"ReportFails", k->ReportFails);
        RegDw(L"State", k->Stable);
    }
    if (!ReadByte(k, k->PonApid, 0x1310, &pon) || !ReadByte(k, k->GpioApid, 0x8D10, &gpio)) {
        k->ReadFails++;
        return;
    }
    now = (UCHAR)(((pon & 0x80) ? K_POWER : 0) | ((pon & 0x40) ? K_DOWN : 0) | ((gpio & 1) ? 0 : K_UP));
    if (now != k->Pending) { k->Pending = now; k->PendingCount = 1; return; }
    if (k->PendingCount < 2) k->PendingCount++;
    if (k->PendingCount < 2 || now == k->Stable) return;
    changed = now ^ k->Stable;
    if ((now & ~k->Stable) & K_POWER) k->PressPower++;
    if ((now & ~k->Stable) & K_UP) k->PressUp++;
    if ((now & ~k->Stable) & K_DOWN) k->PressDown++;
    k->Stable = now;
    RegDw(L"PressPower", k->PressPower); RegDw(L"PressUp", k->PressUp);
    RegDw(L"PressDown", k->PressDown); RegDw(L"State", now);
    if (changed & K_POWER) Submit(k, 1, (now & K_POWER) ? 1 : 0);
    if (changed & (K_UP | K_DOWN))
        Submit(k, 2, (UCHAR)(((now & K_UP) ? 1 : 0) | ((now & K_DOWN) ? 2 : 0)));
}

// Screen off: a look every ~50 ms is enough for the power button (Calm = 0: as fast as with the screen on)
static const GUID kDisplay = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
static volatile LONG gScreen = 1; static ULONG gCalm = 1, gLooks; static PVOID gDispReg;
static NTSTATUS DispCb(LPCGUID g, PVOID v, ULONG n, PVOID c)
{
    UNREFERENCED_PARAMETER(g); UNREFERENCED_PARAMETER(c);
    if (v && n == sizeof(ULONG)) InterlockedExchange(&gScreen, *(ULONG *)v != 0);
    return STATUS_SUCCESS;
}

VOID KeysTimer(WDFTIMER Timer)
{
    KEYS_DEV *k = KeysGet(WdfTimerGetParentObject(Timer));
    Poll(k);
    // Passive-level KMDF timers cannot be periodic: re-arm (stopped by WdfTimerStop(wait)).
    if (!gScreen && !(gLooks++ % 64)) gCalm = RegRd(L"Calm", 1);
    // A change seen once is confirmed after 8 ms: a short press must not end between two slow looks.
    if (k->Running) WdfTimerStart(Timer, WDF_REL_TIMEOUT_IN_MS(k->Pending != k->Stable ? 8 : !gScreen && gCalm && k->PollMs < 30 ? 30 : k->PollMs));
}

NTSTATUS KeysPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Xlat)
{
    KEYS_DEV *k = KeysGet(Device);
    PHYSICAL_ADDRESS pa;
    ULONG ver, cnt;
    VHF_CONFIG cfg;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Raw); UNREFERENCED_PARAMETER(Xlat);

    RegDw(L"Phase", 1);
    if (!RegRd(L"Enable", 0)) { RegDw(L"Phase", 2); return STATUS_SUCCESS; }
    // Failsafe: a start that never reached Phase 9 disarms the next one.
    if (RegRd(L"Starting", 0)) { RegDw(L"Enable", 0); RegDw(L"Starting", 0); RegDw(L"Phase", 3); RegFlush(); return STATUS_SUCCESS; }
    RegDw(L"Starting", 1); RegFlush();

    pa.QuadPart = ARB_CORE; k->Core = MmMapIoSpaceEx(pa, 0x3000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = ARB_CFG;  k->Cfg  = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = ARB_OBS;  k->Obs  = MmMapIoSpaceEx(pa, 0x8000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!k->Core || !k->Cfg || !k->Obs) { Unmap(k); RegDw(L"Phase", 4); RegDw(L"Starting", 0); return STATUS_SUCCESS; }
    ver = READ_REGISTER_ULONG((PULONG)&k->Core[0]);
    cnt = READ_REGISTER_ULONG((PULONG)&k->Core[1]) & 0x7FF;
    RegDw(L"ArbVersion", ver); RegDw(L"ArbCount", cnt);
    if (ver < 0x70000000 || ver >= 0x80000000 || !cnt || cnt > 1024 ||
        !FindApid(k, 0x013, cnt, &k->PonApid) || !FindApid(k, 0x18D, cnt, &k->GpioApid)) {
        Unmap(k); RegDw(L"Phase", 5); RegDw(L"Starting", 0); return STATUS_SUCCESS;
    }
    RegDw(L"PonApid", k->PonApid); RegDw(L"GpioApid", k->GpioApid);
    DumpPeripheral(k, cnt);
    BtEnable(k, cnt);
    {
        UCHAR pon = 0xEE, gpio = 0xEE;
        BOOLEAN a = ReadByte(k, k->PonApid, 0x1310, &pon), b = ReadByte(k, k->GpioApid, 0x8D10, &gpio);
        RegDw(L"FirstPon", a ? pon : 0x100); RegDw(L"FirstGpio", b ? gpio : 0x100);
        if (!a || !b) { Unmap(k); RegDw(L"Phase", 6); RegDw(L"Starting", 0); return STATUS_SUCCESS; }
    }

    VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(Device), sizeof(gDesc), gDesc);
    cfg.VendorID = 0x05C6; cfg.ProductID = 0x0B7E; cfg.VersionNumber = 1;
    st = VhfCreate(&cfg, &k->Vhf);
    RegDw(L"VhfCreate", (ULONG)st);
    if (NT_SUCCESS(st)) {
        st = VhfStart(k->Vhf);
        RegDw(L"VhfStart", (ULONG)st);
        if (NT_SUCCESS(st)) k->VhfStarted = TRUE; else { VhfDelete(k->Vhf, TRUE); k->Vhf = NULL; }
    }
    if (!k->VhfStarted) { Unmap(k); RegDw(L"Phase", 7); RegDw(L"Starting", 0); return STATUS_SUCCESS; }
    k->PollMs = RegRd(L"PollMs", 20);
    if (k->PollMs < 5 || k->PollMs > 200) k->PollMs = 20;
    RegDw(L"Starting", 0);
    RegDw(L"Phase", 9);
    RegFlush();
    return STATUS_SUCCESS;
}

NTSTATUS KeysRelease(WDFDEVICE Device, WDFCMRESLIST Xlat)
{
    KEYS_DEV *k = KeysGet(Device);
    UNREFERENCED_PARAMETER(Xlat);
    k->Running = FALSE;
    WdfTimerStop(k->Timer, TRUE);
    if (k->Vhf) { VhfDelete(k->Vhf, TRUE); k->Vhf = NULL; k->VhfStarted = FALSE; }
    Unmap(k);
    return STATUS_SUCCESS;
}

NTSTATUS KeysD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Prev)
{
    KEYS_DEV *k = KeysGet(Device);
    UNREFERENCED_PARAMETER(Prev);
    k->Running = k->VhfStarted;
    if (k->VhfStarted) WdfTimerStart(k->Timer, WDF_REL_TIMEOUT_IN_MS(k->PollMs));
    return STATUS_SUCCESS;
}

NTSTATUS KeysD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    KEYS_DEV *k = KeysGet(Device);
    UNREFERENCED_PARAMETER(Target);
    k->Running = FALSE;
    WdfTimerStop(k->Timer, TRUE);
    RegDw(L"Polls", k->Polls); RegDw(L"ReadFails", k->ReadFails);
    return STATUS_SUCCESS;
}

NTSTATUS KeysAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES a;
    WDF_TIMER_CONFIG tc;
    WDFDEVICE dev;
    KEYS_DEV *k;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = KeysPrepare;
    pnp.EvtDeviceReleaseHardware = KeysRelease;
    pnp.EvtDeviceD0Entry = KeysD0Entry;
    pnp.EvtDeviceD0Exit = KeysD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, KEYS_DEV);
    st = WdfDeviceCreate(&Init, &a, &dev);
    RegDw(L"AddStatus", (ULONG)st);
    if (!NT_SUCCESS(st)) return st;
    k = KeysGet(dev);
    k->Device = dev;
    k->PollMs = 20;
    if (!gDispReg) (void)PoRegisterPowerSettingCallback(NULL, &kDisplay, DispCb, NULL, &gDispReg);
    WDF_TIMER_CONFIG_INIT(&tc, KeysTimer);
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = dev;
    a.ExecutionLevel = WdfExecutionLevelPassive; // registry stats from the callback
    st = WdfTimerCreate(&tc, &a, &k->Timer);
    RegDw(L"TimerStatus", (ULONG)st);
    return st;
}

static VOID KeysUnload(WDFDRIVER d) { UNREFERENCED_PARAMETER(d); if (gDispReg) { PoUnregisterPowerSettingCallback(gDispReg); gDispReg = NULL; } }

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, PARAMS);
    RegDw(L"Phase", 0);
    WDF_DRIVER_CONFIG_INIT(&cfg, KeysAdd);
    cfg.EvtDriverUnload = KeysUnload;
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
