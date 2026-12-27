// The sound of the two speakers. Left = the earpiece at the top, right = the speaker at the bottom.
// equaliser per speaker -> bass and the rest apart (650 Hz) -> bass limiter (cone travel) -> peak limiter -> slow limiter (coil heat)
// Plain C without the kernel, so that tune/tonetest.c can run the same code on a PC.
#include "tone_eq.inc"
#define TONE_W 96                               // 2 ms of look-ahead per limiter
typedef struct { double x1, x2, y1, y2; } BIQ;
typedef struct { double e, sum, g[TONE_W], v[TONE_W]; int t[TONE_W], head, n, at, now; } LIM;   // v, t: rising queue, its head is the lowest gain wanted in the last TONE_W samples
static struct {
    BIQ eq[2][EQ_N], lo[2][2], hi[2][2];
    LIM low[2], peak;
    double dl[2][TONE_W], dh[2][TONE_W], dp[2][TONE_W];
    double acc[2], heat[2], cool;
    int at, n;
} gT;
static double gLowMax[2] = { 0.36, 0.50 };      // of full scale: with the amplifiers at -6 dB (6 V) that is 2.2 V and 3 V
static double gHeatMax = 0.333 * 0.333;         // mean square: 2 V
static double Biq(BIQ *s, const double *k, double x)
{
    double y = k[0] * x + k[1] * s->x1 + k[2] * s->x2 - k[3] * s->y1 - k[4] * s->y2;
    s->x2 = s->x1; s->x1 = x; s->y2 = s->y1; s->y1 = y;
    return y;
}
static void LimReset(LIM *l) { int i; l->e = 1; l->head = l->n = l->at = l->now = 0; l->sum = TONE_W; for (i = 0; i < TONE_W; i++) l->g[i] = 1; }
// the gain for the sample that came TONE_W - 1 ago: never lets it over max
static double Lim(LIM *l, double m, double max, double rel)
{
    double want = m > max ? max / m : 1.0;
    l->now = (l->now + 1) & 0xFFFFFF;
    if (l->n && ((l->now - l->t[l->head]) & 0xFFFFFF) >= TONE_W) { l->head = (l->head + 1) % TONE_W; l->n--; }
    while (l->n && l->v[(l->head + l->n - 1) % TONE_W] >= want) l->n--;
    l->v[(l->head + l->n) % TONE_W] = want; l->t[(l->head + l->n) % TONE_W] = l->now; l->n++;
    l->e += (1 - l->e) * rel;
    if (l->e > l->v[l->head]) l->e = l->v[l->head];
    l->sum += l->e - l->g[l->at]; l->g[l->at] = l->e;
    if (++l->at == TONE_W) l->at = 0;
    return l->sum / TONE_W;
}
static void ToneReset(void)
{
    int c, i;
    unsigned char *p = (unsigned char *)&gT;
    for (i = 0; i < (int)sizeof gT; i++) p[i] = 0;
    for (c = 0; c < 2; c++) LimReset(&gT.low[c]);
    LimReset(&gT.peak); gT.cool = 1;
}
static double Root(double x)
{
#ifdef __aarch64__
    __asm__("fsqrt %d0, %d0" : "+w"(x)); return x;
#else
    return __builtin_sqrt(x);
#endif
}
static double Abs(double x) { return x < 0 ? -x : x; }
static void Tone(double *y, double gain)        // y: left, right; in and out
{
    int c, i, at = gT.at, old = (at + 1) % TONE_W;
    double m = 0, g, z[2];
    for (c = 0; c < 2; c++) {
        double x = y[c] * gain + (at & 1 ? 1e-15 : -1e-15), l, h;     // never quite zero: tiny leftovers would be slow to calculate
        for (i = 0; i < EQ_N; i++) x = Biq(&gT.eq[c][i], kEq[c][i], x);
        l = Biq(&gT.lo[c][1], kLow, Biq(&gT.lo[c][0], kLow, x));
        h = Biq(&gT.hi[c][1], kHigh, Biq(&gT.hi[c][0], kHigh, x));
        g = Lim(&gT.low[c], Abs(l), gLowMax[c], 0.0003);
        gT.dl[c][at] = l; gT.dh[c][at] = h;
        z[c] = gT.dl[c][old] * g + gT.dh[c][old];
        if (Abs(z[c]) > m) m = Abs(z[c]);
    }
    g = Lim(&gT.peak, m, 0.97, 0.0002);
    for (c = 0; c < 2; c++) {
        double v;
        gT.dp[c][at] = z[c];
        v = gT.dp[c][old] * g;
        gT.acc[c] += v * v;
        v *= gT.cool;
        y[c] = v > 0.98 ? 0.98 : v < -0.98 ? -0.98 : v;
    }
    gT.at = old;
    if (++gT.n == 480) {                        // every 10 ms: heat follows over about 1.5 s
        double t = 1;
        for (c = 0; c < 2; c++) {
            gT.heat[c] += (gT.acc[c] / 480 - gT.heat[c]) * 0.0067; gT.acc[c] = 0;
            if (gT.heat[c] * t > gHeatMax) t = gHeatMax / gT.heat[c];
        }
        t = Root(t);
        gT.cool += (t - gT.cool) * 0.1; gT.n = 0;
    }
}
