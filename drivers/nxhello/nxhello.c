// Pipeline proof: loads, records "Loaded" under its service key, unloads.
#include <ntddk.h>

static void Unload(PDRIVER_OBJECT d) { UNREFERENCED_PARAMETER(d); }

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    HANDLE h;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, L"Loaded");
    ULONG one = 1;
    d->DriverUnload = Unload;
    InitializeObjectAttributes(&oa, reg, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_SET_VALUE, &oa))) {
        ZwSetValueKey(h, &name, 0, REG_DWORD, &one, sizeof(one));
        ZwClose(h);
    }
    return STATUS_SUCCESS;
}

// lld emits no .reloc for an image with no absolute addresses; the ARM64 kernel loader then refuses it (error 487)
void *volatile NxRelocAnchor = (void *)DriverEntry;
