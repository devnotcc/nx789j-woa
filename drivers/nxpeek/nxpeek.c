// NX789J bring-up helper: runs a small list of physical register operations once, at load.
// Service key values: Ops (in, REG_BINARY) = {op, address, value} ULONG triples; op 0 = read32, 1 = write32 (then read back),
// 2 = stall <value> microseconds. Out (REG_BINARY) = one ULONG per op. Done = number of ops executed.
// Reading a block whose clock is off can hang the SoC: only list addresses known to be powered.
#include <ntddk.h>

#define MAX_OPS 512

static ULONG gOut[MAX_OPS];

static ULONG Access(ULONG pa, BOOLEAN write, ULONG value)
{
    PHYSICAL_ADDRESS a;
    volatile ULONG *p;
    ULONG v;
    a.QuadPart = (LONGLONG)(pa & ~0xFFFu);
    p = MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!p) return 0xDEAD0000;
    if (write) {
        p[(pa & 0xFFF) / 4] = value;
        __dmb(_ARM64_BARRIER_SY);
    }
    v = p[(pa & 0xFFF) / 4];
    MmUnmapIoSpace((PVOID)p, 0x1000);
    return v;
}

static void Unload(PDRIVER_OBJECT d)
{
    UNREFERENCED_PARAMETER(d);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    HANDLE h;
    NTSTATUS st;
    PKEY_VALUE_PARTIAL_INFORMATION info;
    ULONG len = sizeof(KEY_VALUE_PARTIAL_INFORMATION) + MAX_OPS * 12, need, n, i;

    d->DriverUnload = Unload;
    InitializeObjectAttributes(&oa, reg, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    st = ZwOpenKey(&h, KEY_ALL_ACCESS, &oa);
    if (!NT_SUCCESS(st)) return st;
    info = ExAllocatePool2(POOL_FLAG_NON_PAGED, len, 'kPxN');
    if (!info) { ZwClose(h); return STATUS_INSUFFICIENT_RESOURCES; }
    RtlInitUnicodeString(&name, L"Ops");
    st = ZwQueryValueKey(h, &name, KeyValuePartialInformation, info, len, &need);
    if (NT_SUCCESS(st) && info->Type == REG_BINARY) {
        const ULONG *op = (const ULONG *)info->Data;
        n = info->DataLength / 12;
        if (n > MAX_OPS) n = MAX_OPS;
        for (i = 0; i < n; i++, op += 3) {
            if (op[0] == 2) {
                KeStallExecutionProcessor(op[2] > 50 ? 50 : op[2]);
                if (op[2] > 50) {
                    LARGE_INTEGER t;
                    t.QuadPart = -10LL * (op[2] > 1000000 ? 1000000 : op[2]);
                    KeDelayExecutionThread(KernelMode, FALSE, &t);
                }
                gOut[i] = 0;
            } else if (!(op[1] & 3)) {
                gOut[i] = Access(op[1], op[0] == 1, op[2]);
            } else {
                gOut[i] = 0xDEAD0001;
            }
        }
        RtlInitUnicodeString(&name, L"Out");
        ZwSetValueKey(h, &name, 0, REG_BINARY, gOut, n * 4);
        RtlInitUnicodeString(&name, L"Done");
        ZwSetValueKey(h, &name, 0, REG_DWORD, &n, sizeof(n));
    }
    ExFreePoolWithTag(info, 'kPxN');
    ZwClose(h);
    return STATUS_SUCCESS;
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
