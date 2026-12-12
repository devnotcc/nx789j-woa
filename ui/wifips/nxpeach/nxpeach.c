#include "nxpeach.h"
#include <initguid.h>
#include <wdmguid.h>

#define PEACH_PCI_ID   0x110e17cbUL
#define PEACH_BAR0     0x200000UL
#define PEACH_BAR2     0x8000UL
#define PEACH_DBIPHYS  0x40000000UL
#define PEACH_DBI_ID   0x011c17cbUL
#define PEACH_INTID    178UL
#define PEACH_MSI_BIT  (1UL << 18)
#define DBI_MSI_STATUS 0x86c

DRIVER_INITIALIZE DriverEntry;
void *volatile NxRelocAnchor = (void *)DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD PeachAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE PeachPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE PeachRelease;
EVT_WDF_DEVICE_D0_ENTRY PeachD0;
EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED PeachD0Post;
EVT_WDF_DEVICE_D0_EXIT_PRE_INTERRUPTS_DISABLED PeachD0PreExit;
EVT_WDF_DEVICE_D0_EXIT PeachD0Exit;
EVT_WDF_DEVICE_SURPRISE_REMOVAL PeachSurprise;
EVT_WDF_INTERRUPT_ISR PeachIsr;
EVT_WDF_INTERRUPT_DPC PeachDpc;
EVT_WDF_INTERRUPT_ENABLE PeachEnable;
EVT_WDF_INTERRUPT_DISABLE PeachDisable;

static ULONG
Count(volatile LONG *Value)
{
    return (ULONG)InterlockedCompareExchange(Value, 0, 0);
}

static NTSTATUS
Report(WDFDEVICE Device, PCWSTR Phase, NTSTATUS Status, BOOLEAN Firmware)
{
    PEACH_DEVICE *p = PeachGet(Device);
    PEACH_BHI_CONTEXT *b = &p->Bhi;
    UNICODE_STRING name, phase;
    WDFKEY key;
    NTSTATUS result, error = STATUS_SUCCESS;
    LARGE_INTEGER time;

    result = WdfDriverOpenParametersRegistryKey(WdfDeviceGetDriver(Device), KEY_WRITE,
                                                WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (!NT_SUCCESS(result)) {
        DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "nxpeach: open report %08lx\n", result);
        return Status;
    }
#define LOG_VALUE(label, type, length, address) do {                        \
        RtlInitUnicodeString(&name, (label));                               \
        result = WdfRegistryAssignValue(key, &name, type, length, address); \
        if (!NT_SUCCESS(result)) error = result;                            \
    } while (0)
#define LOG_DWORD(label, value) do {                                        \
        ULONG number = (ULONG)(value);                                      \
        LOG_VALUE(label, REG_DWORD, sizeof(number), &number);                \
    } while (0)
    LOG_DWORD(L"EffectiveImsiMode", p->Mode);
    LOG_DWORD(L"RequirementsRemoved", 0);
    LOG_DWORD(L"InterruptResources", p->InterruptResources);
    LOG_DWORD(L"PciMessageCount", p->MessageCount);
    LOG_DWORD(L"PciIrqRaw", p->PciIrqRaw);
    LOG_DWORD(L"PciIrqVector", p->PciIrqVector);
    LOG_DWORD(L"PciIrqFlags", p->PciIrqFlags);
    LOG_VALUE(L"Bar0Address", REG_QWORD, sizeof(p->Bar0), &p->Bar0);
    LOG_VALUE(L"Bar2Address", REG_QWORD, sizeof(p->Bar2), &p->Bar2);
    LOG_DWORD(L"SocVersion", p->SocVersion);
    LOG_DWORD(L"SocMajor", (p->SocVersion >> 8) & 0xf);
    LOG_DWORD(L"SocMinor", (p->SocVersion >> 4) & 0xf);
    LOG_DWORD(L"WindowReadback", p->Window);
    LOG_DWORD(L"PciCommand", p->PciCommand);
    LOG_DWORD(L"PciPmcsr", p->Pmcsr);
    LOG_DWORD(L"Msi50", p->MsiCapability);
    LOG_DWORD(L"Msi54", p->MsiAddress);
    LOG_DWORD(L"Msi58", p->MsiData);
    LOG_DWORD(L"Msi5c", p->MsiMask);
    LOG_DWORD(L"Dbi820", p->DbiAddressLo);
    LOG_DWORD(L"Dbi824", p->DbiAddressHi);
    LOG_DWORD(L"Dbi864", p->DbiEnable);
    LOG_DWORD(L"Dbi868", p->DbiMask);
    LOG_DWORD(L"Dbi86c", p->DbiStatus);
    LOG_DWORD(L"IsrCount", Count(&p->IsrCount));
    LOG_DWORD(L"IsrAckCount", Count(&p->IsrAckCount));
    LOG_DWORD(L"LastIsrStatus", Count(&p->LastIsrStatus));
    LOG_DWORD(L"LastIsrReadback", Count(&p->LastIsrReadback));
    if (Firmware) {
        LOG_DWORD(L"BhiSequence", b->Sequence);
        LOG_DWORD(L"BhiMapRegisters", b->MapRegisters);
        LOG_VALUE(L"BhiLogicalAddress", REG_QWORD, sizeof(b->Logical), &b->Logical);
        LOG_DWORD(L"BhiSubmitted", b->Submitted);
        LOG_DWORD(L"BhiTerminal", b->Terminal);
        LOG_DWORD(L"BhiTransferStatus", b->TransferStatus);
        LOG_DWORD(L"BhiBufferRetained", b->Retained);
        LOG_DWORD(L"BhiIsrBefore", b->IsrBefore);
        LOG_DWORD(L"BhiIsrAfter", b->IsrAfter);
        LOG_DWORD(L"BhiAckBefore", b->AckBefore);
        LOG_DWORD(L"BhiAckAfter", b->AckAfter);
        LOG_DWORD(L"BhiStatusRaw", b->After.Status);
        LOG_DWORD(L"BhiExecEnv", b->After.ExecEnv);
        LOG_DWORD(L"BhiMhiStatus", b->After.MhiStatus);
        LOG_DWORD(L"BhiErrorCode", b->After.Error);
        LOG_VALUE(L"BhiBefore", REG_BINARY, sizeof(b->Before), &b->Before);
        LOG_VALUE(L"BhiArmed", REG_BINARY, sizeof(b->Armed), &b->Armed);
        LOG_VALUE(L"BhiAfter", REG_BINARY, sizeof(b->After), &b->After);
        LOG_VALUE(L"BhiStopped", REG_BINARY, sizeof(b->Stopped), &b->Stopped);
    }
    LOG_DWORD(Firmware ? L"BhiResult" : L"ProbeStatus", Status);
    RtlInitUnicodeString(&phase, Phase);
    LOG_VALUE(Firmware ? L"BhiPhase" : L"Phase", REG_SZ, phase.Length + sizeof(WCHAR), phase.Buffer);
    if (Firmware && b->RestartAttempted && !Count(&b->StopRequested)) {
        LOG_VALUE(L"BhiSecondPhase", REG_SZ, phase.Length + sizeof(WCHAR), phase.Buffer);
        LOG_DWORD(L"BhiSecondResult", Status);
    }
    KeQuerySystemTimePrecise(&time);
    if (NT_SUCCESS(error))
        LOG_VALUE(Firmware ? L"BhiReportTime" : L"ReportTime", REG_QWORD, sizeof(time), &time);
#undef LOG_DWORD
#undef LOG_VALUE
    result = ZwFlushKey(WdfRegistryWdmGetHandle(key));
    WdfRegistryClose(key);
    if (!NT_SUCCESS(result) || !NT_SUCCESS(error))
        DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "nxpeach: report/flush %08lx/%08lx\n",
                   error, result);
    return Status;
}

NTSTATUS
PeachLog(WDFDEVICE Device, PCWSTR Phase, NTSTATUS Status)
{
    return Report(Device, Phase, Status, FALSE);
}

NTSTATUS
PeachBhiLog(WDFDEVICE Device, PCWSTR Phase, NTSTATUS Status)
{
    return Report(Device, Phase, Status, TRUE);
}

static ULONG
ReadMode(WDFDRIVER Driver)
{
    WDFKEY key;
    ULONG mode = PeachMemoryOnly;
    UNICODE_STRING name;
    NTSTATUS status = WdfDriverOpenParametersRegistryKey(Driver, KEY_QUERY_VALUE,
                                                        WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&name, L"ImsiMode");
        status = WdfRegistryQueryULong(key, &name, &mode);
        if (NT_SUCCESS(status) && mode == PeachWlan) {
            /* Boot-loop guard: WlanArm 0 = fall back to mode 10, 1 = one boot only, 2 = persistent. */
            ULONG arm = 0;
            UNICODE_STRING armName;
            RtlInitUnicodeString(&armName, L"WlanArm");
            (void)WdfRegistryQueryULong(key, &armName, &arm);
            if (arm == 1) {
                WDFKEY wkey;
                if (NT_SUCCESS(WdfDriverOpenParametersRegistryKey(Driver, KEY_SET_VALUE,
                                                                  WDF_NO_OBJECT_ATTRIBUTES, &wkey))) {
                    (void)WdfRegistryAssignULong(wkey, &armName, 0);
                    WdfRegistryClose(wkey);
                }
            } else if (arm != 2) {
                mode = PeachLink;
            }
        }
        WdfRegistryClose(key);
    }
    return NT_SUCCESS(status) && mode >= PeachMsi && mode <= PeachWlan ? mode : PeachMemoryOnly;
}

BOOLEAN
PeachReadConfig(PEACH_DEVICE *p, ULONG Offset, PVOID Data, ULONG Size)
{
    return p->BusValid &&
           p->Bus.GetBusData(p->Bus.Context, PCI_WHICHSPACE_CONFIG, Data, Offset, Size) == Size;
}

static VOID
ReleaseBus(PEACH_DEVICE *p)
{
    if (p->BusValid) {
        p->Bus.InterfaceDereference(p->Bus.Context);
        p->BusValid = FALSE;
    }
}

NTSTATUS
PeachPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
    PEACH_DEVICE *p = PeachGet(Device);
    ULONG i, memory = 0, count = WdfCmResourceListGetCount(Translated);

    p->Bar0.QuadPart = p->Bar2.QuadPart = p->RawBar0.QuadPart = p->RawBar2.QuadPart = 0;
    p->InterruptResources = p->MessageCount = p->PciIrqRaw = p->PciIrqFlags = p->PciIrqVector = 0;
    PeachLog(Device, L"step-prepare-resources", STATUS_SUCCESS);
    if (WdfCmResourceListGetCount(Raw) != count)
        return PeachLog(Device, L"resource-count-mismatch", STATUS_DEVICE_CONFIGURATION_ERROR);

    for (i = 0; i < count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = WdfCmResourceListGetDescriptor(Raw, i);
        PCM_PARTIAL_RESOURCE_DESCRIPTOR t = WdfCmResourceListGetDescriptor(Translated, i);
        if (!r || !t || r->Type != t->Type)
            return PeachLog(Device, L"resource-pair-mismatch", STATUS_DEVICE_CONFIGURATION_ERROR);
        if (t->Type == CmResourceTypeInterrupt) {
            ++p->InterruptResources;
            p->PciIrqFlags = r->Flags;
            if ((r->Flags & t->Flags) & CM_RESOURCE_INTERRUPT_MESSAGE) {
                p->MessageCount += r->u.MessageInterrupt.Raw.MessageCount;
                p->PciIrqRaw = ((ULONG)r->u.MessageInterrupt.Raw.MessageCount << 16) |
                               (r->u.MessageInterrupt.Raw.Vector & 0xffff);
                p->PciIrqVector = t->u.MessageInterrupt.Translated.Vector;
            } else {
                p->PciIrqRaw = r->u.Interrupt.Vector;
                p->PciIrqVector = t->u.Interrupt.Vector;
            }
        } else if (t->Type == CmResourceTypeMemory) {
            ++memory;
            if ((t->Flags & (CM_RESOURCE_MEMORY_READ_ONLY | CM_RESOURCE_MEMORY_WRITE_ONLY)) ||
                r->u.Memory.Length != t->u.Memory.Length)
                return PeachLog(Device, L"invalid-mmio-resource", STATUS_DEVICE_CONFIGURATION_ERROR);
            if (t->u.Memory.Length == PEACH_BAR0) {
                p->Bar0 = t->u.Memory.Start;
                p->RawBar0 = r->u.Memory.Start;
            }
            if (t->u.Memory.Length == PEACH_BAR2) {
                p->Bar2 = t->u.Memory.Start;
                p->RawBar2 = r->u.Memory.Start;
            }
        }
    }
    if (memory != 2 || !p->Bar0.QuadPart || !p->Bar2.QuadPart)
        return PeachLog(Device, L"missing-pci-bars", STATUS_DEVICE_CONFIGURATION_ERROR);
    if (p->Mode != PeachMemoryOnly && (p->InterruptResources != 1 || p->MessageCount != 1))
        return PeachLog(Device, L"expected-one-native-msi", STATUS_DEVICE_CONFIGURATION_ERROR);
    if (p->Mode >= PeachBhi)
        PeachBhiPrepare(Device);
    return PeachLog(Device, L"resources-prepared", STATUS_SUCCESS);
}

static NTSTATUS
ProbeBar(WDFDEVICE Device)
{
    PEACH_DEVICE *p = PeachGet(Device);
    ULONG config[8] = {0};
    ULONG saved;
    PULONG select = (PULONG)(p->Bar + 0x3278);

    PeachLog(Device, L"step-read-start-config", STATUS_SUCCESS);
    if (!PeachReadConfig(p, 0, config, sizeof(config)))
        return PeachLog(Device, L"pci-config-unreadable", STATUS_DEVICE_NOT_CONNECTED);
    p->PciId = config[0];
    p->PciCommand = config[1] & 0xffff;
    if (p->PciId != PEACH_PCI_ID || !(p->PciCommand & PCI_ENABLE_MEMORY_SPACE) ||
        (config[4] & 7) != 4 || (config[6] & 7) != 4 ||
        (((ULONGLONG)config[5] << 32) | (config[4] & ~0xfUL)) != (ULONGLONG)p->RawBar0.QuadPart ||
        (((ULONGLONG)config[7] << 32) | (config[6] & ~0xfUL)) != (ULONGLONG)p->RawBar2.QuadPart)
        return PeachLog(Device, L"pci-config-bar-mismatch", STATUS_DEVICE_CONFIGURATION_ERROR);
    if (!PeachReadConfig(p, 0x44, &p->Pmcsr, sizeof(p->Pmcsr)) || p->Pmcsr == MAXULONG ||
        (p->Pmcsr & 3))
        return PeachLog(Device, L"pci-not-d0", STATUS_DEVICE_NOT_READY);

    PeachLog(Device, L"step-read-window", STATUS_SUCCESS);
    saved = READ_REGISTER_ULONG(select);
    if (saved == MAXULONG)
        return PeachLog(Device, L"bar0-inaccessible", STATUS_DEVICE_NOT_CONNECTED);
    PeachLog(Device, L"step-select-window", STATUS_SUCCESS);
    WRITE_REGISTER_ULONG(select, 0x40000036);
    p->Window = READ_REGISTER_ULONG(select);
    if (p->Window == MAXULONG)
        return PeachLog(Device, L"window-inaccessible", STATUS_DEVICE_NOT_CONNECTED);
    if ((p->Window & 0x4000003f) == 0x40000036) {
        PeachLog(Device, L"step-read-soc", STATUS_SUCCESS);
        p->SocVersion = READ_REGISTER_ULONG((PULONG)(p->Bar + 0x80000));
        if (p->SocVersion == MAXULONG)
            return PeachLog(Device, L"soc-inaccessible", STATUS_DEVICE_NOT_CONNECTED);
    }
    WRITE_REGISTER_ULONG(select, saved);
    (void)READ_REGISTER_ULONG(select);
    if (((p->SocVersion >> 4) & 0xff) != 0x20)
        return PeachLog(Device, L"unexpected-peach-version", STATUS_NOT_SUPPORTED);
    return STATUS_SUCCESS;
}

static ULONG
DbiRead(PEACH_DEVICE *p, ULONG Offset)
{
    return READ_REGISTER_ULONG((PULONG)(p->Dbi + Offset));
}

VOID
PeachCaptureReceiver(PEACH_DEVICE *p)
{
    p->DbiId = DbiRead(p, 0);
    if (p->DbiId != PEACH_DBI_ID)
        return;
    p->DbiAddressLo = DbiRead(p, 0x820);
    p->DbiAddressHi = DbiRead(p, 0x824);
    p->DbiEnable = DbiRead(p, 0x864);
    p->DbiMask = DbiRead(p, 0x868);
    p->DbiStatus = DbiRead(p, DBI_MSI_STATUS);
}

static BOOLEAN
ReceiverMatches(PEACH_DEVICE *p)
{
    return p->DbiId == PEACH_DBI_ID && p->DbiAddressLo > PAGE_SIZE &&
           (p->DbiAddressLo & (PAGE_SIZE - 1)) == 0x40 && p->DbiAddressHi == 0 &&
           p->DbiEnable == PEACH_MSI_BIT && p->DbiMask == ~PEACH_MSI_BIT &&
           p->DbiStatus != MAXULONG;
}

NTSTATUS
PeachD0(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Previous)
{
    PEACH_DEVICE *p = PeachGet(Device);
    PHYSICAL_ADDRESS dbi;
    NTSTATUS status;
    UNREFERENCED_PARAMETER(Previous);

    p->SocVersion = p->Window = p->Pmcsr = MAXULONG;
    p->MsiCapability = p->MsiAddress = p->MsiData = p->MsiMask = 0;
    p->DbiId = p->DbiAddressLo = p->DbiAddressHi = p->DbiEnable = p->DbiMask = p->DbiStatus = 0;
    InterlockedExchange(&p->IsrArmed, FALSE);
    InterlockedExchange(&p->IsrCount, 0);
    InterlockedExchange(&p->DpcCount, 0);
    InterlockedExchange(&p->IsrNoLatch, 0);
    InterlockedExchange(&p->IsrDpcCoalesced, 0);
    InterlockedExchange(&p->IsrAckCount, 0);
    InterlockedExchange(&p->LastIsrStatus, 0);
    InterlockedExchange(&p->LastIsrReadback, 0);
    if (p->Mode >= PeachBhi) {
        InterlockedExchange(&p->Bhi.StopRequested, FALSE);
        InterlockedExchange(&p->Bhi.HardwareGone, FALSE);
        KeClearEvent(&p->Bhi.Event);
    }

    PeachLog(Device, L"step-query-pci-interface", STATUS_SUCCESS);
    status = WdfFdoQueryForInterface(Device, &GUID_BUS_INTERFACE_STANDARD, (PINTERFACE)&p->Bus,
                                    sizeof(p->Bus), 1, NULL);
    if (!NT_SUCCESS(status))
        return PeachLog(Device, L"pci-interface-failed", status);
    p->BusValid = TRUE;
    if (!p->Bar) {
        PeachLog(Device, L"step-map-bar0", STATUS_SUCCESS);
        p->Bar = MmMapIoSpaceEx(p->Bar0, PEACH_BAR0, PAGE_READWRITE | PAGE_NOCACHE);
    }
    status = p->Bar ? ProbeBar(Device) : PeachLog(Device, L"bar0-map-failed", STATUS_INSUFFICIENT_RESOURCES);
    if (!NT_SUCCESS(status))
        goto fail;
    if (p->Mode == PeachMemoryOnly)
        return PeachLog(Device, L"memory-only", STATUS_SUCCESS);

    if (!p->Dbi) {
        PeachLog(Device, L"step-map-hidden-dbi", STATUS_SUCCESS);
        dbi.QuadPart = PEACH_DBIPHYS;
        p->Dbi = MmMapIoSpaceEx(dbi, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    }
    if (!p->Dbi) {
        status = PeachLog(Device, L"dbi-map-failed", STATUS_INSUFFICIENT_RESOURCES);
        goto fail;
    }
    PeachLog(Device, L"step-check-v2m-receiver", STATUS_SUCCESS);
    PeachCaptureReceiver(p);
    if (!ReceiverMatches(p)) {
        status = PeachLog(Device, L"unexpected-v2m-receiver", STATUS_DEVICE_CONFIGURATION_ERROR);
        goto fail;
    }
    if (p->DbiStatus & PEACH_MSI_BIT) {
        PeachLog(Device, L"step-clear-stale-msi", STATUS_SUCCESS);
        WRITE_REGISTER_ULONG((PULONG)(p->Dbi + DBI_MSI_STATUS), PEACH_MSI_BIT);
        p->DbiStatus = DbiRead(p, DBI_MSI_STATUS);
        if (p->DbiStatus == MAXULONG || (p->DbiStatus & PEACH_MSI_BIT)) {
            status = PeachLog(Device, L"stale-msi-not-cleared", STATUS_IO_DEVICE_ERROR);
            goto fail;
        }
    }
    return PeachLog(Device, L"step-before-native-msi-connect", STATUS_SUCCESS);

fail:
    ReleaseBus(p);
    return status;
}

NTSTATUS
PeachEnable(WDFINTERRUPT Interrupt, WDFDEVICE Device)
{
    UNREFERENCED_PARAMETER(Interrupt);
    InterlockedExchange(&PeachGet(Device)->IsrArmed, TRUE);
    return STATUS_SUCCESS;
}

NTSTATUS
PeachDisable(WDFINTERRUPT Interrupt, WDFDEVICE Device)
{
    UNREFERENCED_PARAMETER(Interrupt);
    InterlockedExchange(&PeachGet(Device)->IsrArmed, FALSE);
    return STATUS_SUCCESS;
}

BOOLEAN
PeachIsr(WDFINTERRUPT Interrupt, ULONG MessageId)
{
    PEACH_DEVICE *p = PeachGet(WdfInterruptGetDevice(Interrupt));
    ULONG status, after;
    UNREFERENCED_PARAMETER(MessageId);
    if (!Count(&p->IsrArmed))
        return FALSE;
    InterlockedIncrement(&p->IsrCount);
    status = DbiRead(p, DBI_MSI_STATUS);
    InterlockedExchange(&p->LastIsrStatus, (LONG)status);
    if (status == MAXULONG)
        return FALSE;
    if (status & PEACH_MSI_BIT) {
        WRITE_REGISTER_ULONG((PULONG)(p->Dbi + DBI_MSI_STATUS), PEACH_MSI_BIT);
        after = DbiRead(p, DBI_MSI_STATUS);
        InterlockedExchange(&p->LastIsrReadback, (LONG)after);
        if (after != MAXULONG && !(after & PEACH_MSI_BIT))
            InterlockedIncrement(&p->IsrAckCount);
    } else {
        // The exclusive PCI MSI still warrants a wake if its receiver latch is already clear.
        InterlockedIncrement(&p->IsrNoLatch);
    }
    if (!WdfInterruptQueueDpcForIsr(Interrupt))
        InterlockedIncrement(&p->IsrDpcCoalesced);
    return TRUE;
}

VOID
PeachDpc(WDFINTERRUPT Interrupt, WDFOBJECT Device)
{
    PEACH_DEVICE *p = PeachGet(Device);
    UNREFERENCED_PARAMETER(Interrupt);
    InterlockedIncrement(&p->DpcCount);
    KeSetEvent(&p->Bhi.Event, IO_NO_INCREMENT, FALSE);
}

/* Apps SMMU (MMU-500, 0x15000000, Gunyah-virtualised view). Firmware leaves sCR0.USFCFG=1 (unmatched streams fault)
   and four stage-1 streams (UFS SID 0x60 -> CB0, USB 0x40, MDSS 0x800, 0x480). Windows has no IORT and never
   touches the SMMU, so UFS works through CB0 with physical addresses, i.e. CB0 is identity for HLOS RAM.
   PCIe0 SIDs 0x1400/0x1401 have no SMR, so the chip's first BHI DMA faulted (chip dropped off the link).
   SmmuShare=1 (Parameters) adds one SMR 0x1400 mask 1 that uses the UFS S2CR (same context bank). Logs before/after. */
#define PEACH_SMMU_PHYS 0x15000000UL
static BOOLEAN
PeachSmmu(WDFDEVICE Device, BOOLEAN AllowWrite)
{
    PEACH_DEVICE *p = PeachGet(Device);
    PHYSICAL_ADDRESS pa;
    volatile ULONG *s;
    ULONG before[16], after[16], i, n, smr, s2cr, share = 0, slot = MAXULONG, have = MAXULONG, ufs = MAXULONG;
    ULONG ufsS2cr = 0, result = 0, cr0, idr0, matches = 0, gfsr;
    BOOLEAN verified = FALSE;
    WDFKEY key = NULL;
    UNICODE_STRING name;

    pa.QuadPart = PEACH_SMMU_PHYS;
    s = (volatile ULONG *)MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (!s)
        return FALSE;
    if (NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfDeviceGetDriver(Device), KEY_READ | KEY_WRITE,
                                                      WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        RtlInitUnicodeString(&name, L"SmmuShare");
        if (!NT_SUCCESS(WdfRegistryQueryULong(key, &name, &share)))
            share = 0;
    }
    cr0 = READ_REGISTER_ULONG((PULONG)&s[0]);
    idr0 = READ_REGISTER_ULONG((PULONG)&s[0x20 / 4]);
    n = idr0 & 0xff;
    if (p->Mode < PeachMhi && n > 128)
        n = 128;
    for (i = 0; i < 8; ++i) {
        before[2 * i] = READ_REGISTER_ULONG((PULONG)&s[(0x800 / 4) + i]);
        before[2 * i + 1] = READ_REGISTER_ULONG((PULONG)&s[(0xc00 / 4) + i]);
    }
    for (i = 0; i < n; ++i) {
        ULONG id, mask;
        smr = READ_REGISTER_ULONG((PULONG)&s[(0x800 / 4) + i]);
        if (!(smr & 0x80000000UL)) {
            if (slot == MAXULONG)
                slot = i;
            continue;
        }
        id = smr & 0xffff;
        mask = (smr >> 16) & 0x7fff;
        s2cr = READ_REGISTER_ULONG((PULONG)&s[(0xc00 / 4) + i]);
        if (id == 0x60 && mask == 0 && ((s2cr >> 16) & 3) == 0) {
            ufs = i;
            ufsS2cr = s2cr;
        }
        if (((0x1400 ^ id) & ~mask & 0x7fff) == 0 || ((0x1401 ^ id) & ~mask & 0x7fff) == 0) {
            have = i;
            ++matches;
        }
    }
    if (AllowWrite && share == 1) {
        if (p->Mode >= PeachMhi &&
            (n != 132 || (cr0 & 0x401) != 0x400 || (ufsS2cr & 0xff) ||
             READ_REGISTER_ULONG((PULONG)&s[0x48 / 4]))) {
            result = 4;                      /* unexpected mode-5 SMMU state */
        } else if (have != MAXULONG) {
            result = 2;                      /* already matched */
        } else if (ufs == MAXULONG || slot == MAXULONG) {
            result = 3;                      /* no UFS template or no free SMR */
        } else {
            WRITE_REGISTER_ULONG((PULONG)&s[(0xc00 / 4) + slot], ufsS2cr);
            KeMemoryBarrier();
            WRITE_REGISTER_ULONG((PULONG)&s[(0x800 / 4) + slot], 0x80000000UL | (1UL << 16) | 0x1400);
            KeMemoryBarrier();
            result = 1;
        }
    }
    for (i = 0; i < 8; ++i) {
        after[2 * i] = READ_REGISTER_ULONG((PULONG)&s[(0x800 / 4) + i]);
        after[2 * i + 1] = READ_REGISTER_ULONG((PULONG)&s[(0xc00 / 4) + i]);
    }
    gfsr = READ_REGISTER_ULONG((PULONG)&s[0x48 / 4]);
    if (AllowWrite && share == 1 && ufs != MAXULONG && (cr0 & 0x400) && !gfsr) {
        ULONG active = result == 1 ? slot : have;
        verified = (result == 1 || (result == 2 && matches == 1)) &&
                   READ_REGISTER_ULONG((PULONG)&s[(0x800 / 4) + active]) == 0x80011400UL &&
                   READ_REGISTER_ULONG((PULONG)&s[(0xc00 / 4) + active]) == ufsS2cr;
    }
    if (key) {
#define SMMU_DWORD(label, value) do { ULONG v_ = (ULONG)(value); RtlInitUnicodeString(&name, label); \
        (void)WdfRegistryAssignValue(key, &name, REG_DWORD, sizeof(v_), &v_); } while (0)
        SMMU_DWORD(L"SmmuCr0", cr0);
        SMMU_DWORD(L"SmmuIdr0", idr0);
        SMMU_DWORD(L"SmmuUfsSlot", ufs);
        SMMU_DWORD(L"SmmuUfsS2cr", ufsS2cr);
        SMMU_DWORD(L"SmmuFreeSlot", slot);
        SMMU_DWORD(L"SmmuPcieSlot", have);
        SMMU_DWORD(L"SmmuResult", result);
        SMMU_DWORD(L"SmmuGfsr", gfsr);
        SMMU_DWORD(L"SmmuVerified", verified);
        RtlInitUnicodeString(&name, L"SmmuBefore");
        (void)WdfRegistryAssignValue(key, &name, REG_BINARY, sizeof(before), before);
        RtlInitUnicodeString(&name, L"SmmuAfter");
        (void)WdfRegistryAssignValue(key, &name, REG_BINARY, sizeof(after), after);
#undef SMMU_DWORD
        (void)ZwFlushKey(WdfRegistryWdmGetHandle(key));
        WdfRegistryClose(key);
    }
    MmUnmapIoSpace((PVOID)s, PAGE_SIZE);
    return verified;
}

NTSTATUS
PeachD0Post(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Previous)
{
    PEACH_DEVICE *p = PeachGet(Device);
    WDF_INTERRUPT_INFO info;
    ULONG config[4] = {0}, ctrl;
    UNREFERENCED_PARAMETER(Previous);
    if (p->Mode == PeachMemoryOnly)
        return STATUS_SUCCESS;

    PeachLog(Device, L"step-after-native-msi-connect", STATUS_SUCCESS);
    WDF_INTERRUPT_INFO_INIT(&info);
    WdfInterruptGetInfo(p->Interrupt, &info);
    if (!info.MessageSignaled || !info.Vector)
        return PeachLog(Device, L"native-msi-not-connected", STATUS_DEVICE_CONFIGURATION_ERROR);
    p->PciIrqVector = info.Vector;
    if (!PeachReadConfig(p, 0x50, config, sizeof(config)))
        return PeachLog(Device, L"msi-capability-unreadable", STATUS_DEVICE_NOT_CONNECTED);
    p->MsiCapability = config[0];
    p->MsiAddress = config[1];
    p->MsiData = config[2];
    p->MsiMask = config[3];
    ctrl = config[0] >> 16;
    PeachCaptureReceiver(p);
    /* pci.sys does not program the MSI capability on this platform (v2m frame, compatibility Express path).
       Program it ourselves: address = iMSI target (DBI 0x820 = frame + 0x40), data = INTID 178, one message. */
    if (!(ctrl & 1) && config[1] == 0 && ReceiverMatches(p) && (config[0] & 0xff) == 5) {
        ULONG v, ok = 1;
        v = p->DbiAddressLo;             ok &= p->Bus.SetBusData(p->Bus.Context, PCI_WHICHSPACE_CONFIG, &v, 0x54, 4) == 4;
        v = PEACH_INTID;                 ok &= p->Bus.SetBusData(p->Bus.Context, PCI_WHICHSPACE_CONFIG, &v, 0x58, 4) == 4;
        v = 0xfffffffe;                  ok &= p->Bus.SetBusData(p->Bus.Context, PCI_WHICHSPACE_CONFIG, &v, 0x5c, 4) == 4;
        v = (config[0] & ~0x00700000UL) | 0x00010000UL;
        ok &= p->Bus.SetBusData(p->Bus.Context, PCI_WHICHSPACE_CONFIG, &v, 0x50, 4) == 4;
        PeachLog(Device, ok ? L"msi-self-programmed" : L"msi-self-program-write-failed", STATUS_SUCCESS);
        if (!PeachReadConfig(p, 0x50, config, sizeof(config)))
            return PeachLog(Device, L"msi-capability-unreadable", STATUS_DEVICE_NOT_CONNECTED);
        p->MsiCapability = config[0];
        p->MsiAddress = config[1];
        p->MsiData = config[2];
        p->MsiMask = config[3];
        ctrl = config[0] >> 16;
    }
    if (!ReceiverMatches(p) || (config[0] & 0xff) != 5 || (ctrl & 0x01f1) != 0x0101 ||
        config[1] != p->DbiAddressLo || (config[2] & 0xffff) != PEACH_INTID || (config[3] & 1))
        return PeachLog(Device, L"native-msi-route-mismatch", STATUS_DEVICE_CONFIGURATION_ERROR);
    PeachLog(Device, L"native-msi-connected", STATUS_SUCCESS);
    if (!PeachSmmu(Device, p->Mode >= PeachBhi) && p->Mode >= PeachMhi) {
        PeachBhiLog(Device, L"mhi-smmu-unverified", STATUS_DEVICE_CONFIGURATION_ERROR);
        return STATUS_SUCCESS;
    }
    if (p->Mode >= PeachBhi) {
        if (p->Bhi.Adapter)
            WdfWorkItemEnqueue(p->Bhi.Work);
        else
            PeachBhiLog(Device, L"bhi-no-dma-adapter", STATUS_INSUFFICIENT_RESOURCES);
    }
    return STATUS_SUCCESS;
}

NTSTATUS
PeachD0PreExit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    PEACH_DEVICE *p = PeachGet(Device);
    UNREFERENCED_PARAMETER(Target);
    if (p->Mode >= PeachBhi)
        PeachBhiStop(Device, !Count(&p->Bhi.HardwareGone));
    return STATUS_SUCCESS;
}

NTSTATUS
PeachD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    PEACH_DEVICE *p = PeachGet(Device);
    UNREFERENCED_PARAMETER(Target);
    InterlockedExchange(&p->IsrArmed, FALSE);
    if (p->Mode >= PeachBhi)
        PeachBhiJoin(&p->Bhi);
    ReleaseBus(p);
    return STATUS_SUCCESS;
}

VOID
PeachSurprise(WDFDEVICE Device)
{
    PEACH_DEVICE *p = PeachGet(Device);
    InterlockedExchange(&p->IsrArmed, FALSE);
    if (p->Mode >= PeachBhi) {
        InterlockedExchange(&p->Bhi.HardwareGone, TRUE);
        InterlockedExchange(&p->Bhi.StopRequested, TRUE);
        KeSetEvent(&p->Bhi.Event, IO_NO_INCREMENT, FALSE);
    }
}

NTSTATUS
PeachRelease(WDFDEVICE Device, WDFCMRESLIST Translated)
{
    PEACH_DEVICE *p = PeachGet(Device);
    UNREFERENCED_PARAMETER(Translated);
    if (p->Mode >= PeachBhi)
        PeachBhiRelease(Device);
    InterlockedExchange(&p->IsrArmed, FALSE);
    ReleaseBus(p);
    if (p->Dbi) {
        MmUnmapIoSpace(p->Dbi, PAGE_SIZE);
        p->Dbi = NULL;
    }
    if (p->Bar) {
        MmUnmapIoSpace(p->Bar, PEACH_BAR0);
        p->Bar = NULL;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
PeachAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDFDEVICE device;
    PEACH_DEVICE *p;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_PNPPOWER_EVENT_CALLBACKS power;
    WDF_INTERRUPT_CONFIG irq;
    WDF_WORKITEM_CONFIG work;
    NTSTATUS status;

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&power);
    power.EvtDevicePrepareHardware = PeachPrepare;
    power.EvtDeviceReleaseHardware = PeachRelease;
    power.EvtDeviceD0Entry = PeachD0;
    power.EvtDeviceD0EntryPostInterruptsEnabled = PeachD0Post;
    power.EvtDeviceD0ExitPreInterruptsDisabled = PeachD0PreExit;
    power.EvtDeviceD0Exit = PeachD0Exit;
    power.EvtDeviceSurpriseRemoval = PeachSurprise;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &power);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, PEACH_DEVICE);
    status = WdfDeviceCreate(&Init, &attrs, &device);
    if (!NT_SUCCESS(status))
        return status;
    p = PeachGet(device);
    p->Mode = ReadMode(Driver);
    p->Bhi.TransferStatus = STATUS_DEVICE_NOT_READY;
    KeInitializeEvent(&p->Bhi.Event, SynchronizationEvent, FALSE);
    if (p->Mode == PeachMemoryOnly)
        return PeachLog(device, L"device-added", STATUS_SUCCESS);

    WDF_INTERRUPT_CONFIG_INIT(&irq, PeachIsr, PeachDpc);
    irq.EvtInterruptEnable = PeachEnable;
    irq.EvtInterruptDisable = PeachDisable;
    irq.ReportInactiveOnPowerDown = WdfFalse;
    PeachLog(device, L"step-create-native-msi-object", STATUS_SUCCESS);
    status = WdfInterruptCreate(device, &irq, WDF_NO_OBJECT_ATTRIBUTES, &p->Interrupt);
    if (!NT_SUCCESS(status) || p->Mode < PeachBhi)
        return PeachLog(device, L"native-msi-object-result", status);
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = device;
    WDF_WORKITEM_CONFIG_INIT(&work, PeachBhiWorker);
    work.AutomaticSerialization = FALSE;
    status = WdfWorkItemCreate(&work, &attrs, &p->Bhi.Work);
    return PeachLog(device, L"bhi-worker-create-result", status);
}

NTSTATUS
DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;
    WDF_DRIVER_CONFIG_INIT(&config, PeachAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}
