// The panel's own refresh rate. The firmware leaves it at 60 Hz; the list below is what Android sends for 120 Hz (dtbo, timing@2).
// Sent over the DSI controller's command FIFO while the picture refresh is paused.
#define DSI_PA     0x0AE94000u
static volatile UCHAR *gDs;
static ULONG Ds(ULONG o) { return READ_REGISTER_ULONG((volatile ULONG *)(gDs + o)); }
static void DsSet(ULONG o, ULONG v) { WRITE_REGISTER_ULONG((volatile ULONG *)(gDs + o), v); __dsb(_ARM64_BARRIER_SY); }
static const UCHAR kHz120[][2] = {
    {0xfe,0x00},{0x2f,0x05},{0xfe,0x5a},{0x4a,0x1a},{0x4b,0x00},{0x52,0x06},{0x53,0x08},{0x55,0x00},{0x5e,0x00},{0x60,0x00},{0x61,0x00},{0x66,0x00},
    {0x69,0x00},{0x6e,0x00},{0x70,0x00},{0x76,0x00},{0x78,0x00},{0x7e,0x00},{0x86,0x00},{0x91,0x12},{0x92,0x0a},{0x93,0x10},{0x94,0x06},{0x98,0x10},
    {0x99,0x00},{0x9b,0x06},{0x9c,0x00},{0xa2,0x00},{0xa7,0x00},{0xaa,0x00},{0xab,0x00},{0xb0,0x00},{0xb3,0x00},{0xb8,0x00},{0xba,0x00},{0xc0,0x00},
    {0xc8,0x00},{0xd0,0x00},{0xdb,0x66},{0xdc,0x5a},{0xdd,0x40},{0xde,0x30},{0xe2,0x55},{0xe3,0x3c},{0xe4,0x36},{0xe5,0x10},{0xe6,0x00},{0xea,0x20},
    {0xeb,0x1e},{0xf0,0x00},{0xf3,0x15},{0xf4,0x16},{0xf9,0x00},{0xfe,0x5b},{0x01,0x12},{0x02,0x12},{0x07,0x00},{0x09,0x0d},{0x0f,0x00},{0x11,0x0a},
    {0x19,0x06},{0x36,0x10},{0x37,0x00},{0x3f,0x00},{0x45,0xfe},{0x46,0x00},{0x47,0x00},{0x4d,0xfa},{0x55,0x00},{0x56,0x00},{0x5e,0x00},{0xfe,0x00} };
static const UCHAR kHz144[][2] = {                              // timing@3 of the same panel
    {0xfe,0x00},{0x2f,0x00},{0xfe,0x5a},{0x4a,0x1a},{0x52,0x06},{0x53,0x08},{0x60,0x00},{0x61,0x00},{0x66,0x00},{0x6e,0x00},{0x70,0x00},{0x76,0x00},
    {0x7e,0x00},{0x86,0x00},{0x91,0x12},{0x92,0x0a},{0x93,0x10},{0x94,0x06},{0x98,0x10},{0x99,0x00},{0x9b,0x06},{0xb0,0x00},{0xb8,0x00},{0xc0,0x00},
    {0xc8,0x00},{0xd0,0x00},{0xdb,0x66},{0xdc,0x5a},{0xdd,0x40},{0xde,0x30},{0xe2,0x55},{0xe3,0x30},{0xe4,0x36},{0xe5,0x10},{0xea,0x20},{0xeb,0x1e},
    {0xf3,0x15},{0xf4,0x16},{0xf9,0x00},{0xfe,0x5b},{0x01,0x12},{0x02,0x12},{0x07,0x00},{0x09,0x00},{0x0f,0x00},{0x11,0x0a},{0x19,0x06},{0x36,0x10},
    {0x37,0x00},{0x3f,0x10},{0x45,0xfe},{0x46,0x10},{0x47,0x10},{0x4d,0xfa},{0x55,0x00},{0x56,0x00},{0x5e,0x00},{0xfe,0x00} };
static const UCHAR kHz60[][2] = { {0xfe,0x00},{0x2f,0x07} };

static BOOLEAN DsWait(ULONG reg, ULONG mask, ULONG want, ULONG ms)      // PASSIVE_LEVEL
{
    LONGLONG end = Now() + (LONGLONG)ms * 10000;
    for (;;) {
        if ((Ds(reg) & mask) == want) return TRUE;
        if (Now() > end) return FALSE;
        KeStallExecutionProcessor(5);
    }
}
static BOOLEAN DcsN(const UCHAR *b, ULONG n)                    // a write of one to three bytes
{
    ULONG dma, dma1, trig, en;
    BOOLEAN ok;
    if (!(Ds(0x04) & 1) || Ds(0x15C) || !DsWait(0x08, 6, 0, 20)) return FALSE;
    dma = Ds(0x3C); dma1 = Ds(0x390); trig = Ds(0x4C); en = Ds(0x110) & 0xA222AA02;
    DsSet(0x110, en | 1);
    DsSet(0x15C, 0x30006);
    DsSet(0x17C, 0xC0390000 | n);
    DsSet(0x17C, (n == 3 ? 0xFF000000 | (ULONG)b[2] << 16 : 0xFFFF0000) | (n > 1 ? (ULONG)b[1] << 8 : 0xFF00) | b[0]);
    DsSet(0x3C, (dma & ~0xC0000000) | 0x14000000);
    DsSet(0x390, dma1 & ~2u);
    DsSet(0x4C, 8);
    DsSet(0x90, 1);
    ok = DsWait(0x110, 1, 1, 50);
    DsSet(0x110, en | 1);
    DsSet(0x15C, 0);
    DsSet(0x1EC, 1); KeStallExecutionProcessor(1); DsSet(0x1EC, 0);
    DsSet(0x3C, dma); DsSet(0x390, dma1); DsSet(0x4C, trig);
    return ok;
}
static BOOLEAN Dcs2(const UCHAR *b) { return DcsN(b, 2); }
static BOOLEAN DcsList(const UCHAR (*l)[2], ULONG n)
{
    for (ULONG i = 0; i < n; i++) {
        if (!Dcs2(l[i])) { Log("panel command %u failed: status %08x interrupts %08x", i, Ds(0x08), Ds(0x110)); return FALSE; }
        KeStallExecutionProcessor(20);
    }
    return TRUE;
}
static ULONG Beats(void)                                        // refreshes in 100 ms
{
    LARGE_INTEGER t;
    ULONG f = Md(R_FRAMES);
    t.QuadPart = -1000000;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
    return Md(R_FRAMES) - f;
}
// The refresh the display controller waits for comes from its own counter; twice the rate is half the count
static BOOLEAN PanelTo120(void)
{
    PHYSICAL_ADDRESS a;
    ULONG tear = Md(R_TEAR), half = (tear & 0xFFFF0000) | ((tear & 0xFFFF) >> 1), n, k;
    BOOLEAN ok = FALSE;
    a.QuadPart = DSI_PA;
    if (!gDs && (gDs = MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE)) == NULL) return FALSE;
    if ((tear & 0xFFFF) == 0x39 || (tear & 0xFFFF) == 0x30) {   // still so from before
        MdSet(R_AUTOREF, 0x80000001); gHz = (tear & 0xFFFF) == 0x39 ? 120 : 144; return TRUE;
    }
    if ((tear & 0xFFFF) != 0x73) { Log("panel timer unexpected: %08x", tear); return FALSE; }
    MdSet(R_AUTOREF, 1);
    if (DsWait(0x08, 6, 0, 60)) {
        ok = DcsList(kHz120, ARRAYSIZE(kHz120));
        if (ok) MdSet(R_TEAR, half);
    } else Log("panel busy: %08x", Ds(0x08));
    MdSet(R_AUTOREF, 0x80000001);
    n = ok ? Beats() : 0;
    Log("panel at 120: commands %s, %u refreshes in 100 ms", ok ? "sent" : "NOT sent", n);
    if (n >= 10) { gHz = 120; return TRUE; }
    MdSet(R_AUTOREF, 1);
    DsWait(0x08, 6, 0, 60);
    k = DcsList(kHz60, ARRAYSIZE(kHz60));
    MdSet(R_TEAR, tear);
    MdSet(R_AUTOREF, 0x80000001);
    Log("panel back at 60: %u, %u refreshes in 100 ms", k, Beats());
    return FALSE;
}
// 120 <-> 144 Hz while the screen is on (PASSIVE_LEVEL). Pictures pause for a moment, the panel keeps showing the last one.
static KEVENT gPanEvt;                                          // one at a time: refresh rate, brightness
static BOOLEAN PanelRate1(ULONG hz)
{
    LONGLONG end = Now() + 1000000;
    ULONG tear = Md(R_TEAR), was = gHz;
    BOOLEAN ok;
    if (hz == gHz) return TRUE;
    if (!gKick || !gDs || (hz != 120 && hz != 144)) return FALSE;
    gHold = 1; KeMemoryBarrier();
    while (gFlying && Now() < end) { TimerWake(); KeStallExecutionProcessor(50); }
    if (gFlying || !DsWait(0x08, 6, 0, 60)) { gHold = 0; Log("panel rate: display busy"); return FALSE; }
    ok = hz == 144 ? DcsList(kHz144, ARRAYSIZE(kHz144)) : DcsList(kHz120, ARRAYSIZE(kHz120));
    if (ok) { MdSet(R_TEAR, (tear & 0xFFFF0000) | (hz == 144 ? 0x30 : 0x39)); ok = KickPeriod(hz); }
    if (!ok) {
        if (was == 144) DcsList(kHz144, ARRAYSIZE(kHz144)); else DcsList(kHz120, ARRAYSIZE(kHz120));
        MdSet(R_TEAR, tear);
        KickPeriod(was);
    } else gHz = hz;
    gBeat = 0; gBeatAt = Now() + 10000;
    KeMemoryBarrier(); gHold = 0;
    Log("panel at %u: %s, a beat is %u us", hz, ok ? "ok" : "FAILED", (ULONG)(gPer / 10));
    return ok;
}
static BOOLEAN PanelSleep(BOOLEAN in);
static BOOLEAN PanelRate(ULONG hz)
{
    BOOLEAN ok;
    KeWaitForSingleObject(&gPanEvt, Executive, KernelMode, FALSE, NULL);
    if (gPanSlept) PanelSleep(FALSE);
    ok = PanelRate1(hz);
    KeSetEvent(&gPanEvt, 0, FALSE);
    return ok;
}

// ---- brightness: DCS 51 with 12 bits, high byte first (dtbo: zte,mdss-dsi-bl-commands). 4064 is Android's own outdoor boost
// (zte,mdss-dsi-hbm-on-commands); registry BlMax sets another end, 2047 was the first one here.
static ULONG gBlCap = 4094;                                     // the most the panel may get now; less while the battery is hot (BlHeat)
static ULONG gBlLog, gBright = 100, gDbv;                               // what Windows asked for, in %; what the panel was told
static volatile LONG gPanDim;                                    // gPanOff: the panel is off; gPanDim: it is on again, but still at brightness 0
static BOOLEAN PanQuiet(void)                                   // pictures pause, so that the line to the panel is free
{
    LONGLONG end = Now() + 1000000;
    gHold = 1; KeMemoryBarrier();
    while (gFlying && Now() < end) { TimerWake(); KeStallExecutionProcessor(50); }
    return !gFlying && DsWait(0x08, 6, 0, 60);
}
// The panel has its own memory: without this it goes on showing the last picture while Windows sleeps. 28 / 29 = display off / on
// (dtbo: qcom,mdss-dsi-off-command). Not 10 (sleep): that would need the whole start-up list again.
// Registry DispIdle = 1: while the panel sleeps the display engine runs from the 19.2 MHz crystal instead of 333 MHz and the clocks of the
// line to the panel stand still. Its registers stay readable (bus clock and power are left alone). gPanEvt held.
static volatile UCHAR *gDcc;                                    // display clock controller, page 0x0AF08000
static LONG gClkIdle; static ULONG gMdpCfg;
static ULONG Dc(ULONG o) { return READ_REGISTER_ULONG((volatile ULONG *)(gDcc + o)); }
static void DcSet(ULONG o, ULONG v) { WRITE_REGISTER_ULONG((volatile ULONG *)(gDcc + o), v); __dsb(_ARM64_BARRIER_SY); (void)Dc(o); }
static BOOLEAN MdpClock(ULONG cfg)
{
    DcSet(0x154, cfg); DcSet(0x150, Dc(0x150) | 1);
    for (ULONG i = 0; i < 500; i++) { if (!(Dc(0x150) & 1)) return TRUE; KeStallExecutionProcessor(2); }
    return FALSE;
}
static BOOLEAN DispClocks(BOOLEAN idle)                         // PASSIVE_LEVEL
{
    static const USHORT line[4] = { 0x004, 0x034, 0x038, 0x044 };       // pixel, byte, byte interface, escape
    PHYSICAL_ADDRESS a;
    BOOLEAN ok = TRUE;
    ULONG i, n;
    if (!!gClkIdle == !!idle) return TRUE;
    a.QuadPart = 0x0AF08000;
    if (!gDcc && (gDcc = MmMapIoSpaceEx(a, 0x1000, PAGE_READWRITE | PAGE_NOCACHE)) == NULL) return FALSE;
    if (idle) {
        if (gFlying || !DsWait(0x08, 6, 0, 60)) return FALSE;
        gMdpCfg = Dc(0x154);
        if (((gMdpCfg >> 8) & 7) != 1 || (Dc(0x010) & 0x80000001) != 1) { Log("display clock not as expected: %08x", gMdpCfg); return FALSE; }
        for (i = 0; i < 4; i++) DcSet(line[i], Dc(line[i]) & ~1u);
        ok = MdpClock(gMdpCfg & ~0x71Fu);
        gClkIdle = 1;
    } else {
        ok = MdpClock(gMdpCfg);
        for (i = 4; i-- > 0;) {
            DcSet(line[i], Dc(line[i]) | 1);
            for (n = 0; n < 500 && (Dc(line[i]) >> 31); n++) KeStallExecutionProcessor(2);
            if (n == 500) ok = FALSE;
        }
        gClkIdle = 0;
        KeStallExecutionProcessor(50);
    }
    Log("display clocks %s: %s (%08x)", idle ? "idle" : "back", ok ? "ok" : "FAILED", Dc(0x154));
    return ok;
}
// Registry PanSleep (1 = default): like Android, 28 is followed by 10 (sleep): the panel's own supplies and oscillator stop. It keeps its settings;
// the refresh rate list is sent again to be sure. Waking takes 120 ms more. gPanEvt held, panel off.
static BOOLEAN PanelSleep(BOOLEAN in)                           // PASSIVE_LEVEL
{
    static const UCHAR page0[2] = { 0xFE, 0x00 }, sleep = 0x10, wake = 0x11;
    LARGE_INTEGER w;
    BOOLEAN ok = FALSE;
    if (!in) DispClocks(FALSE);
    for (ULONG i = 0; i < 3 && !ok; i++) {
        if (PanQuiet()) ok = DcsN(page0, 2) && DcsN(in ? &sleep : &wake, 1);
        if (in && ok) gPanSlept = 1;
        if (!in && ok) {
            w.QuadPart = -1200000; KeDelayExecutionThread(KernelMode, FALSE, &w);
            if (gHz == 144) DcsList(kHz144, ARRAYSIZE(kHz144)); else if (gHz == 120) DcsList(kHz120, ARRAYSIZE(kHz120));
            gPanSlept = 0; gBeat = 0; gBeatAt = Now() + 10000;
        }
        KeMemoryBarrier(); gHold = 0; TimerWake();
    }
    if (!in) gPanSlept = 0;
    if (in && ok && RegGet(L"DispIdle", 0)) { w.QuadPart = -200000; KeDelayExecutionThread(KernelMode, FALSE, &w); DispClocks(TRUE); }
    Log("panel sleep %s: %s", in ? "in" : "out", ok ? "ok" : "FAILED");
    return ok;
}
static BOOLEAN PanelPower(BOOLEAN on)                           // PASSIVE_LEVEL
{
    static const UCHAR page0[2] = { 0xFE, 0x00 }, dark[3] = { 0x51, 0, 0 }, off = 0x28, show = 0x29;
    BOOLEAN ok = FALSE;
    if (!gScrUp || !gDs || !gKick) return FALSE;
    KeWaitForSingleObject(&gPanEvt, Executive, KernelMode, FALSE, NULL);
    if (on == !gPanOff) { KeSetEvent(&gPanEvt, 0, FALSE); return TRUE; }
    if (on && gPanSlept) PanelSleep(FALSE);
    for (ULONG i = 0; i < 3 && !ok; i++) {
        if (PanQuiet()) ok = DcsN(page0, 2) && DcsN(dark, 3) && DcsN(on ? &show : &off, 1);
        KeMemoryBarrier(); gHold = 0; TimerWake();
    }
    if (on) { gPanDim = 1; gPanOff = 0; } else if (ok) {
        gPanOff = 1;
        if (RegGet(L"PanSleep", 1)) { LARGE_INTEGER w; w.QuadPart = -200000; KeDelayExecutionThread(KernelMode, FALSE, &w); PanelSleep(TRUE); }
    }
    KeSetEvent(&gPanEvt, 0, FALSE);
    Log("panel %s: %s", on ? "on" : "off", ok ? "ok" : "FAILED");
    return ok;
}
static BOOLEAN PanelBright(ULONG pct)                           // PASSIVE_LEVEL
{
    static const UCHAR page0[2] = { 0xFE, 0x00 };
    ULONG top = min(max(RegGet(L"BlMax", 4064), 64), 4094);
    ULONG v = 12 + (ULONG)((ULONGLONG)(top - 12) * pct * pct * (100 + 2 * pct) / 3000000);          // between square and cube: fine steps when dark
    UCHAR b[3];
    LONGLONG end;
    BOOLEAN ok = FALSE;
    KeWaitForSingleObject(&gPanEvt, Executive, KernelMode, FALSE, NULL);
    v = min(v, gBlCap);
    if (gPanOff) { KeSetEvent(&gPanEvt, 0, FALSE); return TRUE; }     // gBright is sent when it comes on
    b[0] = 0x51; b[1] = (UCHAR)(v >> 8); b[2] = (UCHAR)v;
    if (gScrUp && gDs && gKick) {
        end = Now() + 1000000;
        gHold = 1; KeMemoryBarrier();
        while (gFlying && Now() < end) { TimerWake(); KeStallExecutionProcessor(50); }
        if (!gFlying && DsWait(0x08, 6, 0, 60)) ok = DcsN(page0, 2) && DcsN(b, 3);
        KeMemoryBarrier(); gHold = 0; TimerWake();
    }
    KeSetEvent(&gPanEvt, 0, FALSE);
    if (ok) { gDbv = v; gPanDim = 0; }
    if (!ok || gBlCap > 4000 || !(++gBlLog % 16)) Log("brightness %u %%: panel %u (most %u) %s", pct, v, gBlCap, ok ? "ok" : "NOT set");
    return ok;
}
static void PanelWake(void) { if (gPanOff) { PanelPower(TRUE); PanelBright(gBright); } }
// Every 2 s: a hot battery takes away the top of the range, in steps too small to notice. The slider in Windows stays where it is.
static ULONG BlLimit(ULONG t)                                   // battery in 0.1 C -> panel value
{
    if (t < 600) return 4094;                                   // emergency only, together with the graphics chip's
    if (t < 630) return 4094 - (t - 600) * 68;                  // 63 C: 2054, the end of Android's ordinary slider
    return 2054;
}
static void BlHeat(void)
{
    ULONG t = 0, to, top, was = gBlCap;
    RTL_QUERY_REGISTRY_TABLE q[2] = { 0 };
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = L"BattC10"; q[0].EntryContext = &t;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_NONE;
    if (!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxtemp", q, NULL, NULL)) || t > 1000) t = 0;
    t = RegGet(L"BlHeatTest", t);                               // testing only
    to = BlLimit(t);
    top = gBlCap > to ? max(to, gBlCap - gBlCap / 25) : min(to, gBlCap + gBlCap / 50 + 1);
    gBlCap = top;
    if (gPanOff && !RegGet(L"PanSleep", 1) == !!gPanSlept) {     // changed while the screen is off (nxbatt's A/B test)
        KeWaitForSingleObject(&gPanEvt, Executive, KernelMode, FALSE, NULL);
        if (gPanOff) PanelSleep(!gPanSlept);
        KeSetEvent(&gPanEvt, 0, FALSE);
    }
    if (gPanSlept && !RegGet(L"DispIdle", 0) == !!gClkIdle) {
        KeWaitForSingleObject(&gPanEvt, Executive, KernelMode, FALSE, NULL);
        if (gPanSlept) DispClocks(!gClkIdle);
        KeSetEvent(&gPanEvt, 0, FALSE);
    }
    if (gPanDim) PanelBright(gBright);                          // came on without a picture: never leave it dark
    if ((t = RegGet(L"PanelTest", 0)) != 0) {                   // testing: off for so many seconds
        LARGE_INTEGER w;
        RegSet(L"PanelTest", 0); w.QuadPart = -10000000LL * min(t, 10);
        LONG was0 = gPanOff;
        PanelPower(FALSE); KeDelayExecutionThread(KernelMode, FALSE, &w); PanelPower(TRUE); PanelBright(gBright);
        if (was0) PanelPower(FALSE);                            // Windows has the screen off
    }
    if (gDbv && gDbv > top) PanelBright(gBright);               // too bright now
    else if (gDbv && gDbv == was && top > was) PanelBright(gBright);    // was held back, may have a little more
}
static VOID BlRef(PVOID c) { UNREFERENCED_PARAMETER(c); }
static NTSTATUS APIENTRY BlLevels(PVOID c, ULONG n, PUCHAR cnt, PUCHAR l)
{
    UNREFERENCED_PARAMETER(c);
    *cnt = 101;
    if (n < 101) return STATUS_BUFFER_TOO_SMALL;
    for (UCHAR i = 0; i <= 100; i++) l[i] = i;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY BlSet(PVOID c, UCHAR pct)
{
    UNREFERENCED_PARAMETER(c);
    if (pct > 100) return STATUS_INVALID_PARAMETER;
    gBright = pct;
    return PanelBright(pct) ? STATUS_SUCCESS : STATUS_DEVICE_BUSY;
}
static NTSTATUS APIENTRY BlGet(PVOID c, PUCHAR pct) { UNREFERENCED_PARAMETER(c); *pct = (UCHAR)gBright; return STATUS_SUCCESS; }
static NTSTATUS Brightness(const PVOID c, PQUERY_INTERFACE q)
{
    DXGK_BRIGHTNESS_INTERFACE *i = (DXGK_BRIGHTNESS_INTERFACE *)q->Interface;
    if (!gKick || !gDs || q->Version != DXGK_BRIGHTNESS_INTERFACE_VERSION_1 || q->Size < sizeof(*i)) return STATUS_NOT_SUPPORTED;
    i->Size = sizeof(*i); i->Version = DXGK_BRIGHTNESS_INTERFACE_VERSION_1; i->Context = (PVOID)c;
    i->InterfaceReference = BlRef; i->InterfaceDereference = BlRef;
    i->GetPossibleBrightness = BlLevels; i->SetBrightness = BlSet; i->GetBrightness = BlGet;
    return STATUS_SUCCESS;
}
