// Test driver for the sound hardware: does one step when it is started, and logs to C:\Windows\Temp\nxsnd.log.
// Parameters: Step 1 look, 2 load the amplifiers' settings (stay off), 3 run the ADSP graph with silence, 4 a quiet tone.
#include <ntddk.h>
#include <ntstrsafe.h>
#define LOG_FILE L"nxsnd.log"
#include "../nxaudio/hw.inc"

static ULONG Reg(PCWSTR name, ULONG def)
{
    RTL_QUERY_REGISTRY_TABLE q[2] = { 0 };
    ULONG v = def;
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)name; q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD; q[0].DefaultData = &def; q[0].DefaultLength = 4;
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxsnd", q, NULL, NULL);
    return v;
}
#define PIECES 8
#define PIECE (480 * 8)                         // 10 ms, 32 bit stereo
static ULONGLONG gPa;
static volatile LONG gDone, gErr, gLeft;
static LONGLONG gT[8];
static void Done(ULONG token, ULONG status)
{
    LONG n = InterlockedIncrement(&gDone);
    if (status) { gErr++; if (gErr < 4) Log("piece %u: status %x", token, status); }
    if (n <= 8) gT[n - 1] = KeQueryUnbiasedInterruptTime();
    if (InterlockedDecrement(&gLeft) >= PIECES) ShmPlay(gPa + PIECE * (token % PIECES), PIECE, token + PIECES);
}
static const LONG gSin[48] = { 0,1305,2588,3827,5000,6088,7071,7934,8660,9239,9659,9914,10000,9914,9659,9239,8660,7934,7071,6088,5000,3827,2588,1305,
    0,-1305,-2588,-3827,-5000,-6088,-7071,-7934,-8660,-9239,-9659,-9914,-10000,-9914,-9659,-9239,-8660,-7934,-7071,-6088,-5000,-3827,-2588,-1305 };
static void Play(BOOLEAN tone)
{
    PHYSICAL_ADDRESS lo = { 0 }, hi, bd = { 0 };
    ULONG size = 0x8000, i, st, on = 0, ms = Reg(L"Ms", 1000), amp = Reg(L"Level", 2), att = Reg(L"Att", 240), which = Reg(L"Amps", 3);
    LONG *b;
    hi.QuadPart = 0xFFFFFFFF;
    b = (LONG *)MmAllocateContiguousMemorySpecifyCache(size, lo, hi, bd, MmNonCached);
    if (!b) return;
    RtlZeroMemory(b, size);
    gPa = (ULONGLONG)MmGetPhysicalAddress(b).QuadPart;
    if (tone) for (i = 0; i < PIECES * 480; i++) b[2 * i] = b[2 * i + 1] = gSin[i % 48] * (LONG)(214748 / 100 * min(amp, 10u));   // 1 kHz, Level % of full scale
    { ULONG l = Reg(L"FillL", 0), r = Reg(L"FillR", 0); if (l | r) for (i = 0; i < size / 8; i++) { b[2 * i] = (LONG)l; b[2 * i + 1] = (LONG)r; } }
    KeMemoryBarrier();
    gInter = Reg(L"Inter", 3); gCapA = Reg(L"CapA", gCapA); gCapB = Reg(L"CapB", gCapB);
    if (!SmmuAdsp(TRUE)) { Log("no smmu entry"); goto out; }
    st = PrmCore(1, TRUE); i = PrmClk(RATE * 64); Log("core %x, clock %x", st, i);
    gSdLine = Reg(L"Line", 2); PinSet(126, 0xC4); PinSet(gSdLine == 2 ? 128 : 127, 0xC4); PinSet(129, 0xC4);    // function 1, no pull, 8 mA
    if ((st = GraphOpen()) != 0) { Log("graph open: %x", st); goto clk; }
    if ((st = GraphFormats(32)) != 0) { Log("formats: %x", st); goto close; }
    if ((st = ShmMap(gPa, size)) != 0) { Log("map: %x", st); goto close; }
    if ((st = GraphOp(1, "prepare")) != 0) { Log("prepare: %x", st); goto unmap; }
    if ((st = GraphOp(2, "start")) != 0) { Log("start: %x", st); goto unmap; }
    gOnDone = Done; gDone = gErr = 0; gLeft = (LONG)(ms / 10);
    gLink.Fast(gLink.X, TRUE);
    for (i = 0; i < PIECES; i++) ShmPlay(gPa + PIECE * i, PIECE, i);
    MsWait(60);
    for (i = 0; i < 2; i++) if (which & (1 << i)) on |= AmpOn(i, att) << i;
    {                                                           // do the I2S pins move?
        static const ULONG pin[4] = { 126, 127, 128, 129 };
        for (i = 0; i < 4; i++) {
            volatile UCHAR *g = Map(TLMM_PA + 0x1000ULL * pin[i], 0x1000);
            ULONG n, hi = 0;
            if (!g) continue;
            for (n = 0; n < 4000; n++) { hi += Rd(g, 4) & 1; KeStallExecutionProcessor(n % 3); }
            Log("pin %u high %u of 4000", pin[i], hi);
            MmUnmapIoSpace((PVOID)g, 0x1000);
        }
        if (on) for (i = 0; i < 2; i++) Log("amplifier %02x: control %x %x i2s %x %x %x, dac %x, i2s events %x count %x, events %x", gAmp[i], AmpRd(gAmp[i], 4), AmpRd(gAmp[i], 5), AmpRd(gAmp[i], 6), AmpRd(gAmp[i], 7), AmpRd(gAmp[i], 8), AmpRd(gAmp[i], 0x20), AmpRd(gAmp[i], 0x26), AmpRd(gAmp[i], 0x27), AmpRd(gAmp[i], 2));
    }
    for (i = 0; i < 2 && on; i++) {                             // what the amplifier measures at the speaker
        LONG n, v, c, vl = 40000, vh = -40000, cl = 40000, ch = -40000;
        for (n = 0; n < 60; n++) { v = (SHORT)AmpRd(gAmp[i], 0x25); c = (SHORT)AmpRd(gAmp[i], 0x24); vl = min(vl, v); vh = max(vh, v); cl = min(cl, c); ch = max(ch, c); KeStallExecutionProcessor(37); }
        Log("amplifier %02x: voltage %d..%d, current %d..%d, temperature %d, supply %x", gAmp[i], vl, vh, cl, ch, AmpRd(gAmp[i], 0x22), AmpRd(gAmp[i], 0x21));
    }
    for (i = 0; i < ms / 10 + 100 && gLeft > 0; i++) MsWait(10);
    Log("played %d pieces, %d wrong; amplifiers %x; status %x %x; first at %u ms steps", gDone, gErr, on, AmpRd(0x35, 1), AmpRd(0x34, 1), (ULONG)((gT[7] - gT[0]) / 70000));
    for (i = 0; i < 2; i++) AmpOff(i);
    gLink.Fast(gLink.X, FALSE);
    GraphOp(3, "stop");
    gOnDone = NULL;
unmap:
    ShmUnmap();
close:
    GraphOp(4, "close");
clk:
    PinSet(126, 1); PinSet(127, 1); PinSet(128, 1); PinSet(129, 1);
    PrmClk(0); PrmCore(1, FALSE);
out:
    MmFreeContiguousMemorySpecifyCache(b, size, MmNonCached);
}
static void Try(const char *what)
{
    ULONG st = GraphOpen();
    Log("%s: %x", what, st);
    if (!st) GraphOp(4, "close");
    LogFlush();
}
static void Search(void)
{
    static const ULONG cap[4] = { 1, 2, 0x0B001000, 0x0B001001 }, pos[4] = { 1, 2, 3, 4 };
    ULONG i;
    PrmCore(1, TRUE); PrmClk(RATE * 64);
    (void)cap;
    for (i = 0; i < 16; i++) {                                  // the whole chain: container types and port counts
        gMod[0] = 0x07001000; gMod[1] = 0x07001005; gMod[2] = 0x07001003; gMod[3] = 0x0700100A; gNA = 3; gNB = 1; gOutB = 0;
        gCapA = 0x0B001000 + (i & 1); gCapB = 0x0B001001; gInA = (i >> 1) & 1; gStack = (i >> 2) & 1 ? 4096 : 8192; gMod[2] = (i >> 3) ? 0x07001015 : 0x07001003;
        Log("type %x in %u stack %u third %x", gCapA, gInA, gStack, gMod[2]); Try("chain");
    }
    gNA = 2; gNB = 0; gInA = 0; gCapA = 0x0B001000; gMod[1] = 0x07001005; Try("ram + decoder, special");
    gCapA = 0x0B001001; Try("ram + decoder, general");
    gMod[0] = 0x07001006; Try("pull + decoder, general"); gCapA = 0x0B001000; Try("pull + decoder, special");
    gMod[0] = 0x07001007; Try("7007 + decoder, special");
    gMod[0] = 0x07001005; gMod[1] = 0x07001003; gInA = 1; Try("decoder + converter");
    gMod[0] = 0x07001000; gNA = 1; for (i = 2; i < 10; i++) { gCapA = 0x0B001000 + i; Log("type %x", gCapA); Try("ram"); }
    (void)pos;
    PrmClk(0); PrmCore(1, FALSE);
}
static VOID Unload(PDRIVER_OBJECT d) { UNREFERENCED_PARAMETER(d); GprDown(); HwClose(); LogFlush(); }
NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING r)
{
    ULONG step = Reg(L"Step", 1);
    UNREFERENCED_PARAMETER(r);
    d->DriverUnload = Unload;
    HwInit();
    Log("---- step %u", step); LogFlush();
    if (I2cUp()) Log("amplifiers: %x %x", AmpRd(0x35, 0), AmpRd(0x34, 0));
    { ULONG u = GprUp(), s = SpfState(); Log("adsp link %u, state %u", u, s); }
    LogFlush();
    if (step == 1) SmmuAdsp(FALSE);
    if (step >= 2 && AmpFile(L"\\SystemRoot\\System32\\drivers\\aw882xx_acf.bin")) { AmpInit(0); AmpInit(1); }
    LogFlush();
    if (step == 9) Search(); else if (step >= 3) Play(step >= 4);
    LogFlush();
    return STATUS_SUCCESS;
}
void *volatile NxRelocAnchor = (void *)DriverEntry;
