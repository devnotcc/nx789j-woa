// nxaudio: the microphone side. The built-in microphones are analog and hang on the WCD9395 codec, which talks SoundWire to the
// audio block: microphone 1 (bottom) -> ADC 1 -> SoundWire port 3 channel 1 -> decimator 2 -> codec DMA -> ADSP -> RAM.
// Everything is switched on for a recording and off again afterwards. PASSIVE_LEVEL, one caller at a time.
#define VA_PA  0x07660000ULL
#define TX_PA  0x06AE0000ULL
#define SWR_PA 0x07630000ULL
#define LPI_PA 0x07760000ULL
#define EE 0x5000                                               // the SoundWire master's registers for our side
static volatile UCHAR *gVa, *gTx, *gSwr, *gRscP;
static ULONG gCdc;                                              // the codec's number on the bus, 0 = none
static ULONG gSwId, gSwDepth;
static ULONG gMicPwr;                                           // what is on: 1 supplies, 2 votes, 4 clocks, 8 pins, 16 bus, 32 microphone, 64 decimator

/* ---------- supplies: through the power firmware, slot 1 of the system side's requests (nxclk uses slot 0) ---------- */
#define TCS1(o) (0xD00 + 0x2A0 + (o))
static void RscW(ULONG o, ULONG v) { ULONG t; Wr(gRscP, o, v); for (t = 0; t < 100 && Rd(gRscP, o) != v; t++) KeStallExecutionProcessor(1); }
static BOOLEAN PwrSet(ULONG addr, ULONG v)
{
    ULONG t, n;
    if (!gRscP && !(gRscP = Map(0x16520000, 0x1000))) return FALSE;
    if (Rd(gRscP, TCS1(0x2C))) { Log("power request slot is in use"); return FALSE; }
    for (n = 0; n < 3; n++) {
        RscW(TCS1(0x24), 0); Wr(gRscP, 0xD08, 2);
        Wr(gRscP, TCS1(0x34), 8 | (1 << 8) | (1 << 16)); Wr(gRscP, TCS1(0x38), addr); Wr(gRscP, TCS1(0x3C), v); RscW(TCS1(0x2C), 1);
        RscW(TCS1(0x24), 1 << 16); Wr(gRscP, TCS1(0x24), (1 << 16) | (1 << 24));
        for (t = 0; t < 2000 && !(Rd(gRscP, TCS1(0x40)) & (1 << 16)); t++) KeStallExecutionProcessor(5);
        if (t == 2000) Log("power request %x = %u: no answer, status %x control %x events %x", addr, v, Rd(gRscP, TCS1(0x40)), Rd(gRscP, TCS1(0x24)), Rd(gRscP, 0xD04));
        RscW(TCS1(0x24), 1 << 16); RscW(TCS1(0x24), 0); RscW(TCS1(0x2C), 0); Wr(gRscP, 0xD08, 2);
        if (t < 2000) return TRUE;
    }
    return FALSE;
}
#define LDOI2 0x42300                                           // codec I/O, 1.2 V
#define BOBB1 0x40000                                           // microphone supply, 3.296 V
static BOOLEAN PwrMic(BOOLEAN on)                               // the values Android uses, nothing else
{
    BOOLEAN ok = TRUE;
    if (on) {
        ok = PwrSet(BOBB1, 3296) && PwrSet(BOBB1 + 4, 1);
        ok = ok && PwrSet(LDOI2, 1200) && PwrSet(LDOI2 + 8, 7) && PwrSet(LDOI2 + 4, 1);
        MsWait(2);
    } else { ok = PwrSet(LDOI2 + 4, 0); ok = PwrSet(BOBB1 + 4, 0) && ok; }
    return ok;
}

/* ---------- SoundWire ---------- */
static void Us(ULONG us) { while (us) { ULONG n = min(us, 50u); KeStallExecutionProcessor(n); us -= n; } }
static ULONG SwNext(void) { gSwId = gSwId < 14 ? gSwId + 1 : 0; return gSwId; }
static void SwRoom(void) { ULONG t; for (t = 0; t < 40 && ((Rd(gSwr, EE + 0x50) >> 8) & 0x1F) >= gSwDepth; t++) Us(250); }
static void SwWr(ULONG dev, ULONG reg, ULONG v) { SwRoom(); Wr(gSwr, EE + 0x20, reg | (SwNext() << 16) | (dev << 20) | (v << 24)); Us(150); }
static void SwAll(ULONG reg, ULONG v) { SwRoom(); Wr(gSwr, EE + 0x20, reg | (0xFu << 16) | (0xFu << 20) | (v << 24)); MsWait(3); }
static LONG SwRd(ULONG dev, ULONG reg)
{
    ULONG id, t, v = 0, k;
    for (k = 0; k < 2; k++) {
        SwRoom(); Us(100);
        id = SwNext();
        Wr(gSwr, EE + 0x24, reg | (id << 16) | (dev << 20) | (1u << 24));
        Us(250);
        for (t = 0; t < 20 && !((Rd(gSwr, EE + 0x50) >> 16) & 0x1F); t++) Us(500);
        if (t == 20) continue;
        for (t = 0; t < 4; t++) { v = Rd(gSwr, EE + 0x40); if (((v >> 8) & 0xF) == id) return (LONG)(v & 0xFF); Us(500); }
    }
    Log("codec register %x: no answer (%x)", reg, v);
    return -1;
}
static void CWr(ULONG reg, ULONG v) { SwWr(gCdc, reg, v); }
static BOOLEAN CBits(ULONG reg, ULONG mask, ULONG v) { LONG w = SwRd(gCdc, reg); if (w < 0) return FALSE; CWr(reg, ((ULONG)w & ~mask) | (v & mask)); return TRUE; }
static void Bits(volatile UCHAR *b, ULONG o, ULONG mask, ULONG v) { Wr(b, o, (Rd(b, o) & ~mask) | v); }

static BOOLEAN LpiPin(ULONG n, ULONG cfg)
{
    volatile UCHAR *p = Map(LPI_PA + 0x1000ULL * n, 0x1000);
    if (!p) return FALSE;
    Wr(p, 0, cfg);
    MmUnmapIoSpace((PVOID)p, 0x1000);
    return TRUE;
}
static void MicDown(void)
{
    if (gMicPwr & 16 && gSwr) { Wr(gSwr, EE + 8, 0xFFFFFFFF); }
    if (gMicPwr & 8) {
        if (gVa) Bits(gVa, 8, 1, 0);                            // bus clock off
        LpiPin(0, 0x5); LpiPin(1, 0x5); LpiPin(2, 0x5); LpiPin(14, 0x5);        // pulled down
        PinSet(101, 0x1);                                       // codec: reset (input, pulled down)
    }
    if (gMicPwr & 4) {
        if (gVa) { Bits(gVa, 0x80, 2, 0); Bits(gVa, 4, 3, 0); Bits(gVa, 0, 1, 0); }
        PrmClkId(0x307, 0); PrmClkId(0x30C, 0);
    }
    if (gMicPwr & 2) { PrmCore(2, FALSE); CoreVote(FALSE); }
    if (gMicPwr & 1) PwrMic(FALSE);
    gMicPwr = 0; gCdc = 0;
}
static void MicUnmap(void)
{
    if (gVa) { MmUnmapIoSpace((PVOID)gVa, 0x1000); gVa = NULL; }
    if (gTx) { MmUnmapIoSpace((PVOID)gTx, 0x1000); gTx = NULL; }
    if (gSwr) { MmUnmapIoSpace((PVOID)gSwr, 0x7000); gSwr = NULL; }
    if (gRscP) { MmUnmapIoSpace((PVOID)gRscP, 0x1000); gRscP = NULL; }
}
// power, clocks, pins and the bus, until the codec answers
static BOOLEAN MicBus(void)
{
    ULONG st, i, v;
    LONG id[4];
    if (!gVa) gVa = Map(VA_PA, 0x1000);
    if (!gTx) gTx = Map(TX_PA, 0x1000);
    if (!gSwr) gSwr = Map(SWR_PA, 0x7000);
    if (!gVa || !gTx || !gSwr) return FALSE;
    gMicPwr = 1;
    if (!PwrMic(TRUE)) { Log("microphone supplies did not come on"); return FALSE; }
    gMicPwr |= 2;
    if ((st = CoreVote(TRUE)) != 0 || (st = PrmCore(2, TRUE)) != 0) { Log("audio block vote: %x", st); return FALSE; }
    gMicPwr |= 4;
    if ((st = PrmClkId(0x30C, 19200000)) != 0 || (st = PrmClkId(0x307, 19200000)) != 0) { Log("codec clocks: %x", st); return FALSE; }
    LogFlush();                                                 // the next line is the first look at the audio block
    v = Rd(gVa, 0);
    Bits(gVa, 0, 1, 1); Bits(gVa, 4, 3, 3); Bits(gVa, 4, 3, 1); Bits(gVa, 0x80, 2, 2);
    Log("va: clock %x -> %x, id %x %x %x %x", v, Rd(gVa, 0), Rd(gVa, 0xC0), Rd(gVa, 0xC4), Rd(gVa, 0xC8), Rd(gVa, 0xCC));
    gMicPwr |= 8;
    LpiPin(0, 0x844); LpiPin(1, 0x846); LpiPin(2, 0x846); LpiPin(14, 0x846);    // SoundWire: function 1, 4 mA, slew 1, data lines hold
    {
        volatile UCHAR *p = Map(TLMM_PA + 0x1000ULL * 101, 0x1000);             // the codec's reset
        if (!p) return FALSE;
        Wr(p, 4, 0); Wr(p, 0, 0x3C0); Us(100); Wr(p, 4, 2); Us(100);
        Log("codec reset pin: %x %x", Rd(p, 0), Rd(p, 4));
        MmUnmapIoSpace((PVOID)p, 0x1000);
    }
    Bits(gVa, 8, 2, 2); Bits(gVa, 8, 1, 1); Bits(gVa, 8, 2, 0);
    LogFlush();
    gMicPwr |= 16;
    v = Rd(gSwr, 0x100);
    gSwDepth = max((v >> 10) & 0x1F, 1u); gSwId = 0;
    Log("bus: version %x, parameters %x", Rd(gSwr, 0), v);
    Wr(gSwr, 8, 1); Wr(gSwr, 8, 1);                             // reset
    Wr(gSwr, 0x1044, 1);
    Wr(gSwr, 0x101C, (1 << 3) | (47 << 16));                    // 50 rows, 2 columns
    Wr(gSwr, 0x500, 1);                                         // number the devices by itself
    Wr(gSwr, 0x1048, (Rd(gSwr, 0x1048) & ~0x3E0000u) | (0x1F << 17));
    Wr(gSwr, 0x314, 3);
    Wr(gSwr, 0x18, 1);
    Wr(gSwr, 4, 2);
    Wr(gSwr, EE + 8, 0xFFFFFFFF); Wr(gSwr, EE + 4, 0);          // no interrupts, we look ourselves
    Wr(gSwr, 4, 3);
    Wr(gSwr, EE + 0x60, 1);
    for (i = 0; i < 100 && !(Rd(gSwr, EE + 0x64) & 1); i++) Us(500);
    Log("bus: link %x after %u, status %x", Rd(gSwr, EE + 0x64), i, Rd(gSwr, 0x104C));
    if (i == 100) return FALSE;
    Wr(gSwr, 0x314, Rd(gSwr, 0x314) | 0x80000000);
    for (i = 0; i < 25 && !gCdc; i++) {
        ULONG n, s;
        MsWait(4);
        s = Rd(gSwr, 0x1090);
        for (n = 1; n <= 5; n++) if (Rd(gSwr, 0x530 + 8 * n) == 0x01170223 && (Rd(gSwr, 0x534 + 8 * n) & 0xFFFF) == 0xE && ((s >> (2 * n)) & 3) && ((s >> (2 * n)) & 3) != 3) gCdc = n;
    }
    Log("bus: devices %x, id1 %x %x, id2 %x %x, events %x; codec is %u after %u", Rd(gSwr, 0x1090), Rd(gSwr, 0x538), Rd(gSwr, 0x53C), Rd(gSwr, 0x540), Rd(gSwr, 0x544), Rd(gSwr, EE), gCdc, i);
    if (!gCdc) return FALSE;
    for (i = 0; i < 4; i++) id[i] = SwRd(gCdc, 0x3401 + i);
    Log("codec: chip %x %x %x %x", id[0], id[1], id[2], id[3]);
    return id[0] >= 0;
}
// the codec's analog side: bias, microphone supply 2.5 V, ADC 1 in its low power mode
static BOOLEAN MicAnalog(ULONG gain)
{
    ULONG i;
    if (!CBits(0x3001, 0xC0, 0xC0)) return FALSE;
    MsWait(10);
    CBits(0x3001, 0x40, 0);
    CBits(0x345B, 2, 2);
    CWr(0x31E1, 0x14); CBits(0x31DF, 0x1F, 8);                  // ADC currents
    for (i = 0; i < 4; i++) CBits(0x306B + 3 * i, 0xE0, 0xE0);  // microphone supplies: noise filter
    CBits(0x308F, 1, 0);
    CBits(0x3022, 0x3F, 30);                                    // 1 V + 30 * 50 mV
    CBits(0x300E, 0x1F, gain);                                  // 1.5 dB steps
    gMicPwr |= 32;
    CBits(0x3409, 0xF0, 0xF0); CBits(0x3408, 0x10, 0x10); CBits(0x3417, 1, 1);
    for (i = 0; i < 4; i++) CBits(0x306C + 3 * i, 7, 1);
    CBits(0x3022, 0xC0, 0x40);
    MsWait(1);
    CBits(0x3127, 7, 1);                                        // ADC 1 <- microphone 1
    CBits(0x3408, 0x18, 0x18); CBits(0x3457, 3, 2);
    CBits(0x300F, 0x40, 0x40); CBits(0x3410, 0x0F, 5); CBits(0x3409, 0x10, 0x10); CBits(0x300F, 0x40, 0);
    Log("codec: bias %x, supply %x, input %x, mode %x, clocks %x %x", SwRd(gCdc, 0x3001), SwRd(gCdc, 0x3022), SwRd(gCdc, 0x3127), SwRd(gCdc, 0x3410), SwRd(gCdc, 0x3408), SwRd(gCdc, 0x3409));
    return TRUE;
}
static void MicAnalogOff(void)
{
    CBits(0x3410, 0x0F, 0); CBits(0x3409, 0x10, 0); CBits(0x3408, 0x18, 0); CBits(0x3127, 7, 0);
    CBits(0x3022, 0xC0, 0); CBits(0x3417, 1, 0); CBits(0x3001, 0x80, 0);
    gMicPwr &= ~32u;
}
// SoundWire: codec port 1 -> our port 3, channel 1, 4.8 MHz, data line 1
static void MicPort(ULONG bank, BOOLEAN on)
{
    ULONG o = 0x10 * bank, m = 0x40 * bank;
    SwWr(gCdc, 0x120 + o, on); SwWr(gCdc, 0x122 + o, 1); SwWr(gCdc, 0x123 + o, 0);
    SwWr(gCdc, 0x124 + o, 0); SwWr(gCdc, 0x125 + o, 0); SwWr(gCdc, 0x128 + o, 1); SwWr(gCdc, 0x102, 0);
    Wr(gSwr, 0x1324 + m, ((on ? 1u : 0u) << 24) | 1); Wr(gSwr, 0x133C + m, 0); Wr(gSwr, 0x1328 + m, 1); Wr(gSwr, 0x1334 + m, 0xF0);
}
static void MicStreamOnBus(BOOLEAN on)
{
    ULONG b = Rd(gSwr, 0x104C) & 1 ? 0 : 1;                     // the bank that is not in use
    CBits(0x3405, b ? 0xF0 : 0x0F, b ? 0x10 : 0x01);
    SwAll(0xE0 + 0x10 * b, 1);
    MicPort(b, on);
    Wr(gSwr, 0x101C + 0x40 * b, (Rd(gSwr, 0x101C + 0x40 * b) & ~0xFF07FFu) | (1 << 3) | 7 | (1 << 8) | (2 << 16));
    SwAll(0x60 + 0x10 * b, (1 << 3) | 7);                       // switch over: 50 rows, 16 columns
    MicPort(!b, on);
    CBits(0x3405, b ? 0x0F : 0xF0, b ? 0x01 : 0x10);
    Log("bus: bank %u, status %x, frame %x, port %x, events %x", b, Rd(gSwr, 0x104C), Rd(gSwr, 0x101C + 0x40 * b), Rd(gSwr, 0x1324 + 0x40 * b), Rd(gSwr, EE));
}
// decimator 2 <- SoundWire microphone 4 (= port 3 channel 1), 48 kHz
static void MicDec(BOOLEAN on, LONG vol)
{
    if (on) {
        Bits(gTx, 0, 1, 1); Bits(gTx, 4, 1, 1);
        Bits(gVa, 0xD0, 0xEE, 0xCC); Bits(gVa, 0xD4, 0xEE, 0xCC); Bits(gVa, 0xD8, 0xEE, 0xCC);
        Bits(gTx, 0x42C, 0x3F, 0x0A);
        Wr(gTx, 0x114, 1); Wr(gTx, 0x110, 5); Bits(gTx, 0x504, 0x86, 0);
        Bits(gTx, 0x500, 0x1F, 0x14);                           // muted, 48 kHz
        Bits(gTx, 0x500, 0x20, 0x20);                           // on
        Bits(gTx, 0x504, 0x60, 0x40);                           // high-pass 150 Hz while it settles
        Bits(gTx, 0x518, 3, 2); Bits(gTx, 0x518, 3, 1); MsWait(6);
        Wr(gTx, 0x50C, (ULONG)vol & 0xFF);
        gMicPwr |= 64;
    } else {
        Bits(gTx, 0x500, 0x10, 0x10); Bits(gTx, 0x500, 0x20, 0); Bits(gTx, 0x500, 0x40, 0x40); Bits(gTx, 0x500, 0x40, 0);
        Bits(gTx, 0x500, 0x10, 0); Wr(gTx, 0x110, 0); Wr(gTx, 0x114, 0);
        Bits(gTx, 4, 1, 0); Bits(gTx, 0, 1, 0);
        gMicPwr &= ~64u;
    }
    Log("decimator: path %x, config %x, in %x %x, gate %x, volume %x, clock %x %x", Rd(gTx, 0x500), Rd(gTx, 0x504), Rd(gTx, 0x110), Rd(gTx, 0x114), Rd(gTx, 0x518), Rd(gTx, 0x50C), Rd(gTx, 0), Rd(gTx, 4));
}
static void MicSettled(void)                                    // 0.3 s after MicDec: the normal high-pass
{
    Bits(gTx, 0x504, 0x60, 0); Bits(gTx, 0x518, 3, 2); Us(21); Bits(gTx, 0x518, 3, 1);
}
static void MicUnmute(void) { Bits(gTx, 0x500, 0x10, 0); }

/* ---------- the graph: codec DMA -> encoder -> RAM ---------- */
#define M_SRC 0x6200
#define M_ENC 0x6201
#define M_RD  0x6202
#define SG_CAP 0x4200
static ULONG gRecMapH, gDmaMask = 4, gDmaIdx = 4;
static ULONG RecOpen(void)
{
    static const GRAPH g = { SG_CAP, 0x5200, 0x5201, M_SRC, 1, 2, 0x0B001001, 0x0B001001, 4, 1, 1, 2, { 0x07001024, 0x07001004, 0x07001001, 0 } };
    ULONG *q, st;
    USHORT *h;
    if ((st = GraphOpenG(&g)) != 0) return st;
    q = PktStart(gCmd, IID_APM, 0x01001006, 32 + 24 + 32 + 24, TRUE);
    q = Param(q, M_SRC, 0x08001017, 16); q[0] = RATE; q[1] = 16 | (1 << 16); q[2] = 1; q += 4;
    q = Param(q, M_SRC, 0x08001018, 8); q[0] = 1; q += 2;
    q = Param(q, M_SRC, 0x08001063, 16); q[0] = 1; q[1] = gDmaIdx; q[2] = gDmaMask; q += 4;       // receive/transmit block, TX 3
    q = Param(q, M_SRC, 0x08001176, 8); q[0] = 0;
    if ((st = Cmd("codec dma")) != 0) return st;
    q = PktStart(gCmd, IID_APM, 0x01001006, 48, TRUE);          // what goes to RAM: 16 bit, 1 channel
    q = Param(q, M_ENC, 0x08001008, 32);
    q[0] = 1; q[1] = 0x09001000; q[2] = 20;
    h = (USHORT *)(q + 3);
    h[0] = 16; h[1] = 1; h[2] = 16; h[3] = 15; h[4] = 1; h[5] = 1; h[6] = 0; h[7] = 1;
    ((UCHAR *)(h + 8))[0] = 3;                                  // centre
    if ((st = Cmd("record format")) != 0) return st;
    q = PktStart(gCmd, IID_APM, 0x01001006, 24, TRUE);
    q = Param(q, M_RD, 0x08001007, 8); q[0] = 1; q[1] = 0;      // one frame per piece
    return Cmd("record pieces");
}
static BOOLEAN ShmRec(ULONGLONG pa, ULONG size, ULONG token)    // give one empty piece; IRQL <= DISPATCH
{
    ULONG k[14];
    ULONG *q = PktStart(k, M_RD, 0x0400100B, 32, FALSE);
    k[4] = token;
    q[0] = (ULONG)pa; q[1] = (SID_A & 0xF) | (ULONG)(pa >> 32); q[2] = gRecMapH; q[3] = size;
    q[4] = q[5] = q[6] = q[7] = 0;                              // no metadata
    return gLink.Up && gLink.Send(gLink.X, k, sizeof(k));
}
