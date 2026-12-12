// nxusbq.sys 0.2 (Claude rework of Gemini USB-1 0.1, original kept as nxusbq.c.gemini):
//   upper filter on the UFX function device instead of a root device, DCTL quirk removed,
//   sub-switches default off except DisableU2Susphy.
// nxusbq.sys - Optional DWC3 USB gadget quirk helper for NX789J (SM8750).
// OFF by default (Parameters\Enable = 0).
// Touches ONLY the DWC3 register page at 0x0A60C000 (within 0x0A600000):
//   - GCTL        (0x0A60C110): bit 0  (DSBLCLKGTNG = 1, dt/live.dts:25280)
//   - GUSB2PHYCFG (0x0A60C200): bit 6  (SUSPHY = 0, dt/live.dts:25287;
//                               ufxsynopsys.sys sets bit 6 at 0x1c0001c44,
//                               0x1c0002490, 0x1c0004c98)
//   - DCTL        (0x0A60C704): bits 9,11 (ACCEPTU1ENA/U2ENA = 0 when
//                               DisableU1U2 != 0, dt/live.dts:25285-25286;
//                               ufxsynopsys.sys sets 0xa00 at 0x1c0025d08)
#include <ntddk.h>
#include <wdf.h>

#define DWC3_C000_BASE  0x0A60C000ULL
#define DWC3_C000_SIZE  0x1000UL
#define REG_GCTL        (0x110 / 4)
#define REG_GUSB2PHYCFG (0x200 / 4)
#define REG_DCTL        (0x704 / 4)

#define PARAMS L"nxusbq\\Parameters"

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD UsbqAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE UsbqPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE UsbqRelease;
EVT_WDF_DEVICE_D0_ENTRY UsbqD0Entry;
EVT_WDF_DEVICE_D0_EXIT UsbqD0Exit;
EVT_WDF_TIMER UsbqTimer;

typedef struct {
    WDFDEVICE Device;
    WDFTIMER Timer;
    volatile ULONG *Regs;
    ULONG Enable;
    ULONG DisableClkGating;
    ULONG DisableU2Susphy;
    ULONG DisableU1U2;
    ULONG PollMs;
    ULONG Applies;
    ULONG WritesGctl;
    ULONG WritesSusphy;
    ULONG WritesDctl;
    ULONG LastGctl;
    ULONG LastSusphy;
    ULONG LastDctl;
} USBQ_DEV;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(USBQ_DEV, UsbqGet)

static VOID RegDw(PCWSTR Name, ULONG v)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, PARAMS, Name, REG_DWORD, &v, sizeof(v));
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
    if (!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, PARAMS, q, NULL, NULL)))
        return Def;
    return v;
}

static VOID ApplyQuirks(USBQ_DEV *u)
{
    ULONG v, nv;
    if (!u->Regs || !u->Enable) return;

    // 1. GCTL (0x0A60C110): set bit 0 (DSBLCLKGTNG)
    v = u->Regs[REG_GCTL];
    u->LastGctl = v;
    if (u->DisableClkGating && !(v & 0x1u)) {
        nv = v | 0x1u;
        u->Regs[REG_GCTL] = nv;
        u->LastGctl = nv;
        u->WritesGctl++;
    }

    // 2. GUSB2PHYCFG (0x0A60C200): clear bit 6 (SUSPHY)
    v = u->Regs[REG_GUSB2PHYCFG];
    u->LastSusphy = v;
    if (u->DisableU2Susphy && (v & 0x40u)) {
        nv = v & ~0x40u;
        u->Regs[REG_GUSB2PHYCFG] = nv;
        u->LastSusphy = nv;
        u->WritesSusphy++;
    }

    u->Applies++;
}

VOID UsbqTimer(WDFTIMER Timer)
{
    USBQ_DEV *u = UsbqGet(WdfTimerGetParentObject(Timer));
    ApplyQuirks(u);
    if ((u->Applies % 40u) == 1u) {
        RegDw(L"Applies", u->Applies);
        RegDw(L"WritesGctl", u->WritesGctl);
        RegDw(L"WritesSusphy", u->WritesSusphy);
        RegDw(L"WritesDctl", u->WritesDctl);
        RegDw(L"LastGctl", u->LastGctl);
        RegDw(L"LastGusb2PhyCfg", u->LastSusphy);
        RegDw(L"LastDctl", u->LastDctl);
    }
}

NTSTATUS UsbqPrepare(WDFDEVICE Dev, WDFCMRESLIST Raw, WDFCMRESLIST Trans)
{
    USBQ_DEV *u = UsbqGet(Dev);
    PHYSICAL_ADDRESS pa;
    UNREFERENCED_PARAMETER(Raw);
    UNREFERENCED_PARAMETER(Trans);

    u->Enable = RegRd(L"Enable", 0);
    u->DisableClkGating = RegRd(L"DisableClkGating", 0);
    u->DisableU2Susphy = RegRd(L"DisableU2Susphy", 1);
    u->DisableU1U2 = 0; // removed in 0.2 (DCTL RMW unsafe; U1/U2 are SuperSpeed-only)
    u->PollMs = RegRd(L"PollMs", 100);
    if (u->PollMs < 50) u->PollMs = 50;

    RegDw(L"Enable", u->Enable);
    RegDw(L"DisableClkGating", u->DisableClkGating);
    RegDw(L"DisableU2Susphy", u->DisableU2Susphy);
    RegDw(L"DisableU1U2", u->DisableU1U2);
    RegDw(L"PollMs", u->PollMs);

    if (!u->Enable) {
        RegDw(L"Phase", 1); // loaded, disabled by default
        return STATUS_SUCCESS;
    }

    pa.QuadPart = DWC3_C000_BASE;
    u->Regs = (volatile ULONG *)MmMapIoSpaceEx(pa, DWC3_C000_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (!u->Regs) {
        RegDw(L"Phase", 0xE1);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RegDw(L"Phase", 2);
    return STATUS_SUCCESS;
}

NTSTATUS UsbqRelease(WDFDEVICE Dev, WDFCMRESLIST Trans)
{
    USBQ_DEV *u = UsbqGet(Dev);
    UNREFERENCED_PARAMETER(Trans);
    if (u->Regs) {
        MmUnmapIoSpace((PVOID)u->Regs, DWC3_C000_SIZE);
        u->Regs = NULL;
    }
    return STATUS_SUCCESS;
}

NTSTATUS UsbqD0Entry(WDFDEVICE Dev, WDF_POWER_DEVICE_STATE Prev)
{
    USBQ_DEV *u = UsbqGet(Dev);
    UNREFERENCED_PARAMETER(Prev);
    if (u->Enable && u->Regs) {
        ApplyQuirks(u);
        WdfTimerStart(u->Timer, WDF_REL_TIMEOUT_IN_MS(u->PollMs));
    }
    return STATUS_SUCCESS;
}

NTSTATUS UsbqD0Exit(WDFDEVICE Dev, WDF_POWER_DEVICE_STATE Target)
{
    USBQ_DEV *u = UsbqGet(Dev);
    UNREFERENCED_PARAMETER(Target);
    WdfTimerStop(u->Timer, TRUE);
    return STATUS_SUCCESS;
}

NTSTATUS UsbqAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES a;
    WDF_TIMER_CONFIG tc;
    WDFDEVICE dev;
    USBQ_DEV *u;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Driver);

    // 0.2: upper filter on URS\VEN_QCOM&DEV_0C8B&FUNCTION (ufxsynopsys). As an upper filter our D0Entry runs after
    // ufxsynopsys powered the controller up and our D0Exit before it powers it down, so the timer below never
    // touches DWC3 registers while the block is unclocked (that would be a bus error -> crash on this SoC).
    WdfFdoInitSetFilter(Init);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = UsbqPrepare;
    pnp.EvtDeviceReleaseHardware = UsbqRelease;
    pnp.EvtDeviceD0Entry = UsbqD0Entry;
    pnp.EvtDeviceD0Exit = UsbqD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, USBQ_DEV);
    st = WdfDeviceCreate(&Init, &a, &dev);
    if (!NT_SUCCESS(st)) return st;

    u = UsbqGet(dev);
    u->Device = dev;
    WDF_TIMER_CONFIG_INIT_PERIODIC(&tc, UsbqTimer, 100);
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = dev;
    a.ExecutionLevel = WdfExecutionLevelPassive;
    return WdfTimerCreate(&tc, &a, &u->Timer);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, PARAMS);
    RegDw(L"Phase", 0);
    WDF_DRIVER_CONFIG_INIT(&cfg, UsbqAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
