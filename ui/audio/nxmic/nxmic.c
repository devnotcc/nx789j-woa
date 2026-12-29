// Test driver for the microphones: does one step when it is started, switches everything off again, logs to C:\Windows\Temp\nxmic.log.
// Step 1 supplies only (Ms long), 2 bus and codec, 3 + analog part, port and decimator, 4 + recording (Ms) to C:\Windows\Temp\nxmic.raw
#include <ntddk.h>
#include <ntstrsafe.h>
#define LOG_FILE L"nxmic.log"
#include "../nxaudio/hw.inc"
#include "../nxaudio/mic.inc"
static ULONG Reg(PCWSTR name, ULONG def)
{
    RTL_QUERY_REGISTRY_TABLE q[2] = { 0 };
    ULONG v = def;
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)name; q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD; q[0].DefaultData = &def; q[0].DefaultLength = 4;
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxmic", q, NULL, NULL);
    return v;
}
#define PIECES 8
#define SLOT 0x1000                             // one piece each, far apart
static ULONGLONG gPa;
static UCHAR *gBuf, *gOut;
static ULONG gOutMax, gPieceLen;
static volatile LONG gGot, gBad, gOutLen, gRun;
static void Got(ULONG token, ULONG status, ULONG bytes)
{
    LONG n = InterlockedIncrement(&gGot);
    if (n <= 4) Log("piece %u: status %x, %u bytes", token, status, bytes);
    if (status) { gBad++; if (gBad > 20) return; }
    else if (bytes <= SLOT && (ULONG)gOutLen + bytes <= gOutMax) { RtlCopyMemory(gOut + gOutLen, gBuf + SLOT * (token % PIECES), bytes); gOutLen += (LONG)bytes; }
    if (gRun) ShmRec(gPa + SLOT * (token % PIECES), gPieceLen, token + PIECES);
}
static void Save(void)
{
    IO_STATUS_BLOCK io;
    HANDLE h;
    UNICODE_STRING n = RTL_CONSTANT_STRING(L"\\SystemRoot\\Temp\\nxmic.raw");
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateFile(&h, GENERIC_WRITE | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0))) return;
    ZwWriteFile(h, NULL, NULL, NULL, &io, gOut, (ULONG)gOutLen, NULL, NULL);
    ZwClose(h);
}
static void Record(ULONG ms)
{
    PHYSICAL_ADDRESS lo = { 0 }, hi, bd = { 0 };
    ULONG st, i;
    hi.QuadPart = 0xFFFFFFFF;
    gPieceLen = Reg(L"Piece", 480); gDmaIdx = Reg(L"Index", 4); gDmaMask = Reg(L"Mask", 4);
    gOutMax = ms * 96 + 65536;
    gBuf = (UCHAR *)MmAllocateContiguousMemorySpecifyCache(PIECES * SLOT, lo, hi, bd, MmNonCached);
    gOut = (UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, gOutMax, 'cimN');
    if (!gBuf || !gOut) goto out;
    RtlZeroMemory(gBuf, PIECES * SLOT);
    gPa = (ULONGLONG)MmGetPhysicalAddress(gBuf).QuadPart;
    if (!SmmuAdsp(TRUE)) { Log("no smmu entry"); goto out; }
    if ((st = RecOpen()) != 0) { Log("record graph: %x", st); goto close; }
    if ((st = ShmMapH(&gRecMapH, gPa, PIECES * SLOT)) != 0) { Log("map: %x", st); goto close; }
    if ((st = GraphOpS(SG_CAP, 1, "prepare")) != 0) { Log("prepare: %x", st); goto unmap; }
    gOnRead = Got; gRun = 1;
    if ((st = GraphOpS(SG_CAP, 2, "start")) != 0) { Log("start: %x", st); goto unmap; }
    FastVote(TRUE);
    for (i = 0; i < PIECES; i++) ShmRec(gPa + SLOT * i, gPieceLen, i);
    MsWait(100); MicUnmute();
    MsWait(200); MicSettled();
    MsWait(ms);
    gRun = 0;
    Log("recorded %d pieces, %d wrong, %d bytes; bus events %x, link %x", gGot, gBad, gOutLen, Rd(gSwr, EE), Rd(gSwr, EE + 0x64));
    FastVote(FALSE);
    GraphOpS(SG_CAP, 3, "stop");
unmap:
    gRun = 0;
    ShmUnmapH(&gRecMapH);
close:
    GraphOpS(SG_CAP, 4, "close");
    gOnRead = NULL;
    if (gOutLen) Save();
out:
    if (gBuf) MmFreeContiguousMemorySpecifyCache(gBuf, PIECES * SLOT, MmNonCached);
    if (gOut) ExFreePoolWithTag(gOut, 'cimN');
    gBuf = gOut = NULL;
}
static VOID Unload(PDRIVER_OBJECT d) { UNREFERENCED_PARAMETER(d); GprDown(); HwClose(); LogFlush(); }
NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING r)
{
    ULONG step = Reg(L"Step", 1), ms = min(Reg(L"Ms", 1000), 10000u), u, s;
    UNREFERENCED_PARAMETER(r);
    d->DriverUnload = Unload;
    HwInit();
    Log("---- step %u", step); LogFlush();
    if (step == 1) {
        u = PwrMic(TRUE); Log("supplies on: %u", u); LogFlush();
        MsWait(ms);
        u = PwrMic(FALSE); Log("supplies off: %u", u);
        MicUnmap(); LogFlush();
        return STATUS_SUCCESS;
    }
    u = GprUp(); s = u ? SpfState() : 0;
    Log("adsp link %u, state %u", u, s); LogFlush();
    if (!u) return STATUS_SUCCESS;
    if (MicBus() && step >= 3) {
        LogFlush();
        if (MicAnalog(Reg(L"Gain", 12))) {
            LogFlush();
            MicStreamOnBus(TRUE); LogFlush();
            MicDec(TRUE, (LONG)Reg(L"Vol", 0)); LogFlush();
            if (step >= 4) Record(ms);
            MicDec(FALSE, 0);
            MicStreamOnBus(FALSE);
            MicAnalogOff();
        }
    }
    LogFlush();
    MicDown(); MicUnmap();
    Log("everything off"); LogFlush();
    return STATUS_SUCCESS;
}
void *volatile NxRelocAnchor = (void *)DriverEntry;
