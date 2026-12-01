#include <ntifs.h>
#include "nxpeach.h"

#define BHI_SEQUENCE     0x3fffffffUL
#define MHI_REGLEN       0x00
#define MHI_BHIOFF       0x28
#define MHI_BHIEOFF      0x2c
#define MHI_CTRL         0x38
#define MHI_STATUS       0x48
#define MHI_RESET        0x02UL
#define MHI_SYSERR       0x04UL
#define MHI_STATE        0xff00UL
#define BHI_BASE         0x100
#define BHI_MINOR        0x00
#define BHI_MAJOR        0x04
#define BHI_ADDR_LO      0x08
#define BHI_ADDR_HI      0x0c
#define BHI_SIZE         0x10
#define BHI_TXDB         0x18
#define BHI_INTVEC       0x20
#define BHI_EE           0x28
#define BHI_STATUS       0x2c
#define BHI_ERR          0x30
#define BHI_DBG1         0x34
#define BHI_DBG2         0x38
#define BHI_DBG3         0x3c

static volatile LONG BhiIssued;

static ULONGLONG
Now100ns(VOID)
{
    ULONG64 qpc;
    return KeQueryInterruptTimePrecise(&qpc);
}

static BOOLEAN
Flag(volatile LONG *Value)
{
    return InterlockedCompareExchange(Value, 0, 0) != 0;
}

static ULONG
Rd(PEACH_DEVICE *p, ULONG Offset)
{
    return READ_REGISTER_ULONG((PULONG)(p->Bar + Offset));
}

static VOID
Wr(PEACH_DEVICE *p, ULONG Offset, ULONG Value)
{
    WRITE_REGISTER_ULONG((PULONG)(p->Bar + Offset), Value);
}

static BOOLEAN
Capture(PEACH_DEVICE *p, PEACH_BHI_REGS *r)
{
    RtlFillMemory(r, sizeof(*r), 0xff);
    r->MhiLength = Rd(p, MHI_REGLEN);
    r->BhiOffset = Rd(p, MHI_BHIOFF);
    if (r->MhiLength != 0x100 || r->BhiOffset != BHI_BASE)
        return FALSE;
    r->BhieOffset = Rd(p, MHI_BHIEOFF);
    r->MhiCtrl = Rd(p, MHI_CTRL);
    r->MhiStatus = Rd(p, MHI_STATUS);
    r->Minor = Rd(p, BHI_BASE + BHI_MINOR);
    r->Major = Rd(p, BHI_BASE + BHI_MAJOR);
    r->ImageLo = Rd(p, BHI_BASE + BHI_ADDR_LO);
    r->ImageHi = Rd(p, BHI_BASE + BHI_ADDR_HI);
    r->ImageSize = Rd(p, BHI_BASE + BHI_SIZE);
    r->Doorbell = Rd(p, BHI_BASE + BHI_TXDB);
    r->IntVec = Rd(p, BHI_BASE + BHI_INTVEC);
    r->ExecEnv = Rd(p, BHI_BASE + BHI_EE);
    r->Status = Rd(p, BHI_BASE + BHI_STATUS);
    r->Error = Rd(p, BHI_BASE + BHI_ERR);
    r->Debug1 = Rd(p, BHI_BASE + BHI_DBG1);
    r->Debug2 = Rd(p, BHI_BASE + BHI_DBG2);
    r->Debug3 = Rd(p, BHI_BASE + BHI_DBG3);
    // INTVEC legitimately reads as all ones before the first transfer.
    return r->MhiCtrl != MAXULONG && r->MhiStatus != MAXULONG && r->ExecEnv != MAXULONG &&
           r->Status != MAXULONG && r->Minor != MAXULONG && r->Major != MAXULONG;
}

static NTSTATUS
ConsumeArmAndGetPath(WDFDEVICE Device, PWCHAR Path, ULONG Capacity)
{
    WDFKEY key;
    ULONG armed = 0, type = 0, bytes = 0, i;
    UNICODE_STRING name;
    static const WCHAR prefix[] = L"\\??\\";
    const ULONG prefixChars = RTL_NUMBER_OF(prefix) - 1;
    PWCHAR dos = Path + prefixChars;
    NTSTATUS status;
    status = WdfDriverOpenParametersRegistryKey(WdfDeviceGetDriver(Device),
        KEY_QUERY_VALUE | KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (!NT_SUCCESS(status))
        return status;
    RtlInitUnicodeString(&name, L"BhiArm");
    status = WdfRegistryQueryULong(key, &name, &armed);
    if (!NT_SUCCESS(status) || armed != 1) {
        status = STATUS_NOT_FOUND;
        goto done;
    }
    status = WdfRegistryAssignULong(key, &name, 0);
    if (!NT_SUCCESS(status))
        goto done;
    // Early in boot the hive may not be flushable yet (STATUS_REGISTRY_IO_FAILED). Retry briefly, then
    // continue: BhiArm=0 is already set in memory and a re-run also needs a fresh pcie-once boot.
    {
        LARGE_INTEGER delay;
        ULONG tries;
        NTSTATUS flush = STATUS_UNSUCCESSFUL;
        delay.QuadPart = -5000000; // 500 ms
        for (tries = 0; tries < 10; ++tries) {
            flush = ZwFlushKey(WdfRegistryWdmGetHandle(key));
            if (NT_SUCCESS(flush))
                break;
            (void)KeDelayExecutionThread(KernelMode, FALSE, &delay);
        }
        RtlInitUnicodeString(&name, L"BhiArmFlushStatus");
        (void)WdfRegistryAssignULong(key, &name, (ULONG)flush);
        RtlInitUnicodeString(&name, L"BhiArmFlushTries");
        (void)WdfRegistryAssignULong(key, &name, tries);
    }
    RtlInitUnicodeString(&name, L"BhiFirmwarePath");
    status = WdfRegistryQueryValue(key, &name, (Capacity - prefixChars) * sizeof(WCHAR),
                                   dos, &bytes, &type);
    if (!NT_SUCCESS(status))
        goto done;
    if (type != REG_SZ || (bytes % sizeof(WCHAR)) || bytes < 5 * sizeof(WCHAR) ||
        dos[bytes / sizeof(WCHAR) - 1] != UNICODE_NULL ||
        !((dos[0] >= L'A' && dos[0] <= L'Z') || (dos[0] >= L'a' && dos[0] <= L'z')) ||
        dos[1] != L':' || dos[2] != L'\\') {
        status = STATUS_OBJECT_NAME_INVALID;
        goto done;
    }
    for (i = 3; i + 1 < bytes / sizeof(WCHAR); ++i) {
        if (dos[i] == UNICODE_NULL || dos[i] == L':') {
            status = STATUS_OBJECT_NAME_INVALID;
            goto done;
        }
    }
    RtlCopyMemory(Path, prefix, prefixChars * sizeof(WCHAR));
done:
    WdfRegistryClose(key);
    return status;
}

static NTSTATUS
ReadImage(PWSTR Path, PUCHAR Image, PHANDLE Firmware)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attr;
    IO_STATUS_BLOCK iosb;
    FILE_STANDARD_INFORMATION info;
    LARGE_INTEGER offset = {0};
    HANDLE file;
    ULONG entry;
    NTSTATUS status;

    RtlInitUnicodeString(&name, Path);
    InitializeObjectAttributes(&attr, &name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenFile(&file, FILE_READ_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attr, &iosb,
                        FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
    if (!NT_SUCCESS(status))
        return status;
    status = ZwQueryInformationFile(file, &iosb, &info, sizeof(info), FileStandardInformation);
    if (NT_SUCCESS(status)) {
        if (info.EndOfFile.QuadPart != PEACH_FW_BYTES) {
            status = STATUS_INVALID_IMAGE_FORMAT;
        } else {
            status = ZwReadFile(file, NULL, NULL, NULL, &iosb, Image, PEACH_SBL_BYTES, &offset, NULL);
            if (NT_SUCCESS(status) && iosb.Information != PEACH_SBL_BYTES)
                status = STATUS_END_OF_FILE;
        }
    }
    if (NT_SUCCESS(status)) {
        RtlCopyMemory(&entry, Image + 24, sizeof(entry));
        if (RtlCompareMemory(Image, "\x7f""ELF\x01\x01\x01", 7) != 7 ||
            Image[18] != 40 || Image[19] || entry != 0x017eb800)
            status = STATUS_INVALID_IMAGE_FORMAT;
    }
    if (NT_SUCCESS(status))
        *Firmware = file;
    else
        ZwClose(file);
    return status;
}

VOID
PeachBhiPrepare(WDFDEVICE Device)
{
    PEACH_DEVICE *p = PeachGet(Device);
    DEVICE_DESCRIPTION desc = {0};
    PDMA_OPERATIONS ops;
    if (p->Bhi.Retained)
        return;
    desc.Version = DEVICE_DESCRIPTION_VERSION3;
    desc.Master = TRUE;
    desc.Dma32BitAddresses = TRUE;
    desc.InterfaceType = PCIBus;
    desc.MaximumLength = PEACH_SBL_BYTES;
    desc.DmaAddressWidth = 32;
    PeachBhiLog(Device, L"step-get-dma-adapter", STATUS_SUCCESS);
    p->Bhi.Adapter = IoGetDmaAdapter(WdfDeviceWdmGetPhysicalDevice(Device), &desc,
                                     &p->Bhi.MapRegisters);
    if (p->Bhi.Adapter) {
        ops = p->Bhi.Adapter->DmaOperations;
        if (ops->Size < FIELD_OFFSET(DMA_OPERATIONS, AllocateCommonBufferEx) +
                        sizeof(ops->AllocateCommonBufferEx) ||
            !ops->AllocateCommonBufferEx || !ops->FreeCommonBuffer) {
            ops->PutDmaAdapter(p->Bhi.Adapter);
            p->Bhi.Adapter = NULL;
            PeachBhiLog(Device, L"bhi-adapter-no-common-buffer", STATUS_NOT_SUPPORTED);
        }
    }
}

static VOID
FreeBuffer(PEACH_BHI_CONTEXT *b)
{
    if (b->Common) {
        b->Adapter->DmaOperations->FreeCommonBuffer(b->Adapter, PEACH_SBL_BYTES,
                                                    b->Logical, b->Common, FALSE);
        b->Common = NULL;
    }
}

static NTSTATUS
SubmitAndWait(WDFDEVICE Device)
{
    PEACH_DEVICE *p = PeachGet(Device);
    PEACH_BHI_CONTEXT *b = &p->Bhi;
    LARGE_INTEGER wait;
    ULONGLONG deadline, grace = 0;
    ULONG status, mhi, ee, state, cmd, pm, seed;
    NTSTATUS result = STATUS_IO_TIMEOUT;

    if (!PeachReadConfig(p, 4, &cmd, sizeof(cmd)) || cmd == MAXULONG ||
        (cmd & (PCI_ENABLE_MEMORY_SPACE | PCI_ENABLE_BUS_MASTER)) !=
        (PCI_ENABLE_MEMORY_SPACE | PCI_ENABLE_BUS_MASTER) ||
        !PeachReadConfig(p, 0x44, &pm, sizeof(pm)) || pm == MAXULONG || (pm & 3))
        return PeachBhiLog(Device, L"bhi-needs-pci-d0-bme", STATUS_DEVICE_NOT_READY);
    p->PciCommand = cmd & 0xffff;
    p->Pmcsr = pm;
    PeachBhiLog(Device, L"step-bhi-preflight", STATUS_SUCCESS);
    if (!Capture(p, &b->Before) || b->Before.ExecEnv != 0 || b->Before.Status != 0 ||
        b->Before.ImageLo == MAXULONG || b->Before.ImageHi == MAXULONG ||
        b->Before.ImageSize == MAXULONG ||
        !(b->Before.Major | b->Before.Minor) ||
        (b->Before.MhiCtrl & (MHI_RESET | MHI_STATE)) ||
        (b->Before.MhiStatus & (MHI_SYSERR | MHI_STATE)))
        return PeachBhiLog(Device, L"bhi-not-fresh-pbl", STATUS_DEVICE_NOT_READY);
    if (Flag(&b->StopRequested))
        return STATUS_CANCELLED;

    b->Programmed = TRUE;
    PeachBhiLog(Device, L"step-bhi-program", STATUS_SUCCESS);
    Wr(p, BHI_BASE + BHI_INTVEC, 0);
    Wr(p, BHI_BASE + BHI_STATUS, 0);
    Wr(p, BHI_BASE + BHI_ADDR_HI, 0);
    Wr(p, BHI_BASE + BHI_ADDR_LO, b->Logical.LowPart);
    Wr(p, BHI_BASE + BHI_SIZE, PEACH_SBL_BYTES);
    if (!Capture(p, &b->Armed) || b->Armed.IntVec != 0 || b->Armed.ImageHi != 0 ||
        b->Armed.ImageLo != b->Logical.LowPart || b->Armed.ImageSize != PEACH_SBL_BYTES ||
        b->Armed.ExecEnv != 0 || b->Armed.Status != 0)
        return PeachBhiLog(Device, L"bhi-program-readback", STATUS_IO_DEVICE_ERROR);
    if (Flag(&b->StopRequested))
        return STATUS_CANCELLED;

    seed = (ULONG)KeQueryPerformanceCounter(NULL).QuadPart;
    b->Sequence = RtlRandomEx(&seed) & BHI_SEQUENCE;
    if (!b->Sequence)
        b->Sequence = 1;
    KeClearEvent(&b->Event);
    b->IsrBefore = (ULONG)InterlockedCompareExchange(&p->IsrCount, 0, 0);
    b->AckBefore = (ULONG)InterlockedCompareExchange(&p->IsrAckCount, 0, 0);
    PeachBhiLog(Device, L"step-bhi-doorbell", STATUS_SUCCESS);
    if (Flag(&b->StopRequested))
        return STATUS_CANCELLED;
    if (InterlockedCompareExchange(&BhiIssued, TRUE, FALSE))
        return PeachBhiLog(Device, L"bhi-already-issued", STATUS_DEVICE_BUSY);

    result = PeachMhiArmRddm(p);
    if (!NT_SUCCESS(result))
        return PeachBhiLog(Device, L"bhi-rddm-arm-failed", result);
    if (Flag(&b->StopRequested) || Flag(&b->HardwareGone))
        return STATUS_CANCELLED;
    result = STATUS_IO_TIMEOUT;

    // The common buffer is noncached. Order its contents and register writes before TXDB.
    KeMemoryBarrier();
    b->Submitted = TRUE;
    Wr(p, BHI_BASE + BHI_TXDB, b->Sequence);
    deadline = Now100ns() + 20000000ULL;
    wait.QuadPart = -100000; // 10 ms polling fallback even if no interrupt arrives.
    while (!Flag(&b->StopRequested)) {
        ULONGLONG now;
        status = Rd(p, BHI_BASE + BHI_STATUS);
        mhi = Rd(p, MHI_STATUS);
        ee = Rd(p, BHI_BASE + BHI_EE);
        if (status == MAXULONG || mhi == MAXULONG || ee == MAXULONG) {
            result = STATUS_DEVICE_NOT_CONNECTED;
            break;
        }
        now = Now100ns();
        state = status >> 30;
        if (state == 2 || state == 3) {
            b->Terminal = TRUE;
            result = state == 2 ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR;
            if (!grace)
                grace = now + 500000ULL; // Allow the final MSI to reach the ISR.
            if ((ULONG)InterlockedCompareExchange(&p->IsrAckCount, 0, 0) != b->AckBefore ||
                now >= grace)
                break;
        } else if (mhi & MHI_SYSERR) {
            result = STATUS_DEVICE_PROTOCOL_ERROR;
            break;
        }
        if (now >= deadline)
            break;
        (void)KeWaitForSingleObject(&b->Event, Executive, KernelMode, FALSE, &wait);
    }

    if (Flag(&b->StopRequested) && !b->Terminal)
        result = STATUS_CANCELLED;
    if (!Flag(&b->HardwareGone) && result != STATUS_DEVICE_NOT_CONNECTED) {
        (void)Capture(p, &b->After);
        if (!Flag(&b->HardwareGone))
            PeachCaptureReceiver(p);
    } else {
        RtlFillMemory(&b->After, sizeof(b->After), 0xff);
    }
    b->IsrAfter = (ULONG)InterlockedCompareExchange(&p->IsrCount, 0, 0);
    b->AckAfter = (ULONG)InterlockedCompareExchange(&p->IsrAckCount, 0, 0);
    b->TransferStatus = result;

    return PeachBhiLog(Device, b->Terminal ? (NT_SUCCESS(result) ? L"bhi-success" : L"bhi-error") :
                       result == STATUS_IO_TIMEOUT ? L"bhi-timeout" : L"bhi-incomplete", result);
}

VOID
PeachBhiWorker(WDFWORKITEM WorkItem)
{
    WDFDEVICE device = WdfWorkItemGetParentObject(WorkItem);
    PEACH_DEVICE *p = PeachGet(device);
    PEACH_BHI_CONTEXT *b = &p->Bhi;
    WCHAR path[280];
    HANDLE firmware = NULL;
    PUCHAR image;
    PHYSICAL_ADDRESS maximum;
    NTSTATUS status;

    if (Flag(&b->StopRequested))
        return;
    if (Flag(&BhiIssued) || b->Retained || b->Common) {
        PeachBhiLog(device, L"bhi-requires-fresh-pcie-boot", STATUS_DEVICE_BUSY);
        return;
    }
    status = ConsumeArmAndGetPath(device, path, RTL_NUMBER_OF(path));
    if (!NT_SUCCESS(status)) {
        PeachBhiLog(device, status == STATUS_NOT_FOUND ? L"bhi-disarmed" : L"bhi-arm-or-path-failed",
                    status);
        return;
    }
    RtlFillMemory(&b->Before, sizeof(b->Before), 0xff);
    b->Armed = b->After = b->Stopped = b->Before;
    b->Sequence = b->IsrBefore = b->IsrAfter = b->AckBefore = b->AckAfter = 0;
    b->Logical.QuadPart = 0;
    PeachBhiLog(device, L"step-bhi-read-file", STATUS_SUCCESS);
    image = ExAllocatePool2(POOL_FLAG_NON_PAGED, PEACH_SBL_BYTES, 'ihBN');
    if (!image) {
        PeachBhiLog(device, L"bhi-file-buffer-failed", STATUS_INSUFFICIENT_RESOURCES);
        return;
    }
    status = ReadImage(path, image, &firmware);
    if (NT_SUCCESS(status) && p->Mode >= PeachMhi && !Flag(&b->StopRequested))
        status = PeachMhiPrepare(device, firmware);
    if (firmware)
        ZwClose(firmware);
    if (!NT_SUCCESS(status) || Flag(&b->StopRequested)) {
        PeachBhiLog(device, L"bhi-file-not-ready", NT_SUCCESS(status) ? STATUS_CANCELLED : status);
        ExFreePoolWithTag(image, 'ihBN');
        PeachMhiCleanup(p);
        return;
    }

    PeachBhiLog(device, L"step-bhi-allocate-common-buffer", STATUS_SUCCESS);
    maximum.QuadPart = MAXULONG;
    b->Common = b->Adapter->DmaOperations->AllocateCommonBufferEx(b->Adapter, &maximum, PEACH_SBL_BYTES,
                                                                  &b->Logical, FALSE, MM_ANY_NODE_OK);
    if (b->Common && b->Logical.QuadPart >= PAGE_SIZE &&
        b->Logical.QuadPart <= (LONGLONG)MAXULONG + 1 - PEACH_SBL_BYTES &&
        !(b->Logical.QuadPart & (PAGE_SIZE - 1))) {
        RtlCopyMemory(b->Common, image, PEACH_SBL_BYTES);
        status = STATUS_SUCCESS;
    } else {
        status = b->Common ? STATUS_INVALID_ADDRESS : STATUS_INSUFFICIENT_RESOURCES;
        FreeBuffer(b);
    }
    ExFreePoolWithTag(image, 'ihBN');
    if (!NT_SUCCESS(status)) {
        PeachBhiLog(device, L"bhi-common-buffer-failed", status);
        PeachMhiCleanup(p);
        return;
    }
    status = SubmitAndWait(device);
    if (p->Mode >= PeachMhi && b->Terminal && NT_SUCCESS(status))
        PeachMhiRun(device);
    PeachMhiCollectRddm(p);
    PeachMhiCleanup(p);
}

static BOOLEAN
ResetMhi(PEACH_DEVICE *p)
{
    PEACH_BHI_CONTEXT *b = &p->Bhi;
    LARGE_INTEGER wait;
    ULONG ctrl;
    BOOLEAN seen = FALSE;
    ULONGLONG deadline;
    if (!Capture(p, &b->Stopped))
        return FALSE;

    deadline = Now100ns() + 2500000ULL;
    wait.QuadPart = -10000; // 1 ms, 250 ms total.
    Wr(p, MHI_CTRL, (b->Stopped.MhiCtrl & ~MHI_STATE) | MHI_RESET);
    do {
        if (Flag(&b->HardwareGone))
            return FALSE;
        ctrl = Rd(p, MHI_CTRL);
        if (ctrl == MAXULONG)
            return FALSE;
        if (ctrl & MHI_RESET) {
            seen = TRUE;
        } else if (Capture(p, &b->Stopped) && b->Stopped.ExecEnv == 0 &&
                   b->Stopped.Status == 0 && !(b->Stopped.MhiStatus & (MHI_STATE | MHI_SYSERR)) &&
                   (seen || (b->Armed.Doorbell != b->Sequence && b->After.Doorbell == b->Sequence &&
                             b->Stopped.Doorbell == 0))) {
            return TRUE;
        }
        KeDelayExecutionThread(KernelMode, FALSE, &wait);
    } while (Now100ns() < deadline);
    return FALSE;
}

static BOOLEAN
RestoreSetup(PEACH_DEVICE *p)
{
    PEACH_BHI_CONTEXT *b = &p->Bhi;
    if (Flag(&b->HardwareGone) || !Capture(p, &b->Stopped))
        return FALSE;
    Wr(p, BHI_BASE + BHI_ADDR_HI, b->Before.ImageHi);
    Wr(p, BHI_BASE + BHI_ADDR_LO, b->Before.ImageLo);
    Wr(p, BHI_BASE + BHI_SIZE, b->Before.ImageSize);
    Wr(p, BHI_BASE + BHI_INTVEC, b->Before.IntVec);
    Wr(p, BHI_BASE + BHI_STATUS, b->Before.Status);
    return Capture(p, &b->Stopped) && b->Stopped.ImageHi == b->Before.ImageHi &&
           b->Stopped.ImageLo == b->Before.ImageLo && b->Stopped.ImageSize == b->Before.ImageSize &&
           b->Stopped.IntVec == b->Before.IntVec && b->Stopped.Status == b->Before.Status;
}

VOID
PeachBhiJoin(PEACH_BHI_CONTEXT *b)
{
    InterlockedExchange(&b->StopRequested, TRUE);
    KeSetEvent(&b->Event, IO_NO_INCREMENT, FALSE);
    WdfWorkItemFlush(b->Work);
}

VOID
PeachBhiStop(WDFDEVICE Device, BOOLEAN HardwareAvailable)
{
    PEACH_DEVICE *p = PeachGet(Device);
    PEACH_BHI_CONTEXT *b = &p->Bhi;
    BOOLEAN quiesced, restored = TRUE;

    PeachBhiJoin(b);
    PeachMhiCleanup(p);
    if (p->Mode >= PeachMhi && (b->Submitted || b->Retained)) {
        // Only a fresh pcie-once boot supplies a verified reset for mission mode.
        b->Retained = TRUE;
        PeachBhiLog(Device, L"bhi-stop-buffer-retained", STATUS_DEVICE_BUSY);
        return;
    }
    if (!b->Common)
        return;

    quiesced = !b->Submitted || b->Terminal;
    if (b->Programmed) {
        restored = FALSE;
        if (HardwareAvailable && !Flag(&b->HardwareGone)) {
            if (b->Submitted) {
                PeachBhiLog(Device, L"step-bhi-stop-reset", STATUS_SUCCESS);
                restored = ResetMhi(p);
                quiesced |= restored;
            } else {
                restored = TRUE; // We never gave the device a doorbell.
            }
            if (restored)
                restored = RestoreSetup(p);
        }
    }

    if (quiesced && (!b->Submitted || restored)) {
        FreeBuffer(b);
        b->Programmed = FALSE;
        b->Retained = FALSE;
        PeachBhiLog(Device, restored ? L"bhi-stopped" : L"bhi-stop-setup-unverified",
                    restored ? STATUS_SUCCESS : STATUS_DEVICE_PROTOCOL_ERROR);
    } else {
        // Do not return uncertain DMA pages to Windows. The adapter and buffer stay pinned
        // until the owner resets the hardware on the next one-shot PCIe boot.
        b->Retained = TRUE;
        PeachBhiLog(Device, L"bhi-stop-buffer-retained", STATUS_DEVICE_BUSY);
    }
}

VOID
PeachBhiRelease(WDFDEVICE Device)
{
    PEACH_BHI_CONTEXT *b = &PeachGet(Device)->Bhi;
    PeachBhiJoin(b);
    if (b->Common && !b->Retained)
        PeachBhiStop(Device, FALSE);
    if (b->Adapter && !b->Retained)
        b->Adapter->DmaOperations->PutDmaAdapter(b->Adapter);
    // WDM allocation is deliberate: KMDF device deletion must not free a quarantined buffer.
    b->Adapter = NULL;
    b->Common = NULL;
}
