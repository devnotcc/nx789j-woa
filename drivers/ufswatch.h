// Takes notes about the storage controller (standard UFSHCI registers, clocks always on). On 2026-12-29 the storage stood still for 30 s and more when the
// phone was hot, twice for good: the chip did not answer, because Windows had not trained the link. nxufs does that now.
// Black box +0xE000: [1] stalls, [2] last look, [3] longest ms, [5] us of the last one; +0x100 32 x 8 words stalls { us, kind, IS, IE, HCS, open, done, soc };
// +0x500 88 x 8 words, one per second { us, soc, open, done, IS, HCS, level little | big << 8, longest wait of this second }.
static volatile UCHAR *gUfs;
static ULONG gUfsStalls, gUfsLong, gUfsKind;
#define UF(o) (*(volatile ULONG *)(gUfs + (o)))
static void UfsWatch(ULONG ms, LONG soc, ULONG lvls)
{
    static ULONG was, stuck, pend, told, sec, worst, n;
    ULONG is, ie, db, cnr;
    if (!gUfs) return;
    db = UF(0x58); is = UF(0x20); ie = UF(0x24);
    stuck = db && db == was ? stuck + ms : 0; was = db;
    pend = (is & ie) ? pend + ms : 0;
    if (stuck > worst) worst = stuck;
    if (stuck > gUfsLong) gUfsLong = stuck;
    if (!stuck && !pend) told = 0;
    if ((stuck >= 5000 || pend >= 100) && !told) {
        told = 1; cnr = UF(0x5C);
        gUfsKind = (is & ie) ? 1 : cnr ? 2 : 3;             // 1 interrupt lost, 2 done but nobody told, 3 no answer from the chip
        if (gBb) {
            volatile ULONG *e = gBb + 0x40 + 8 * (gUfsStalls & 31);
            e[0] = BbUs(); e[1] = gUfsKind; e[2] = is; e[3] = ie; e[4] = UF(0x30); e[5] = db; e[6] = cnr; e[7] = (ULONG)soc;
        }
        gUfsStalls++; BbSet(1, gUfsStalls); BbSet(5, BbUs());
    }
    BbSet(2, BbUs()); BbSet(3, gUfsLong);
    if ((sec += ms) >= 1000) {
        sec = 0;
        if (gBb) {
            volatile ULONG *e = gBb + 0x140 + 8 * (n++ % 88);
            e[0] = BbUs(); e[1] = (ULONG)soc; e[2] = db; e[3] = UF(0x5C); e[4] = is; e[5] = UF(0x30); e[6] = lvls; e[7] = worst;
        }
        worst = 0;
    }
}
