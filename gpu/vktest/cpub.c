// cpub: real clock of every core, memory latency and bandwidth (one core, all cores), all-core speed over time
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <arm_neon.h>
static double now(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (double)c.QuadPart / f.QuadPart; }
static double ghz(double s)                             // a chain of dependent adds runs one per cycle
{
    double t = now(), e; uint64_t n = 0, x = 1;
    do { for (int i = 0; i < 1000; i++) __asm__ volatile("add %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1\nadd %0,%0,#1" : "+r"(x)); n += 10000; e = now() - t; } while (e < s);
    return n / e / 1e9;
}
#define BUF (256u << 20)
static uint8_t *A, *B; static volatile LONG go; static double secs = 1; static int what, nthr; static double got[8];
static double rd(uint8_t *p, size_t n) { uint8x16_t s = vdupq_n_u8(0); for (size_t i = 0; i < n; i += 128) { uint8x16x4_t a = vld1q_u8_x4(p + i), b = vld1q_u8_x4(p + i + 64); s = veorq_u8(s, veorq_u8(veorq_u8(a.val[0], a.val[1]), veorq_u8(b.val[2], b.val[3]))); } volatile uint8_t k = vgetq_lane_u8(s, 0); (void)k; return n; }
static DWORD WINAPI W(void *v)
{
    int i = (int)(intptr_t)v; size_t part = BUF / nthr & ~4095u, o = part * i; double n = 0, t, e;
    while (!go) YieldProcessor();
    t = now();
    do { if (what == 0) n += rd(A + o, part); else if (what == 1) { memset(B + o, (int)n, part); n += part; } else { memcpy(B + o, A + o, part); n += part; } e = now() - t; } while (e < secs);
    got[i] = n / e / 1e9; return 0;
}
static double bw(int w, int n) { HANDLE h[8]; double s = 0; what = w; nthr = n; go = 0; for (int i = 0; i < n; i++) { h[i] = CreateThread(0, 0, W, (void *)(intptr_t)i, 0, 0); } Sleep(20); go = 1; WaitForMultipleObjects(n, h, TRUE, INFINITE); for (int i = 0; i < n; i++) { s += got[i]; CloseHandle(h[i]); } return s; }
static double lat(size_t size)                          // random walk, one line of 128 bytes each
{
    size_t n = size / 128, i; uint32_t *o = malloc(n * 4); for (i = 0; i < n; i++) o[i] = i; uint64_t r = 88172645463325252ull;
    for (i = n - 1; i > 0; i--) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; size_t j = r % i; uint32_t t = o[i]; o[i] = o[j]; o[j] = t; }
    for (i = 0; i < n; i++) *(void **)(A + (size_t)o[i] * 128) = A + (size_t)o[(i + 1) % n] * 128;
    void **p = (void **)A; double t = now(), e; uint64_t c = 0; do { for (i = 0; i < 20000; i++) { p = *(void ***)p; __asm__ volatile("" : "+r"(p)); } c += 20000; e = now() - t; } while (e < .5); volatile void *k = p; (void)k; free(o); return e / c * 1e9;
}
static volatile LONG64 total; static volatile LONG stop;
static DWORD WINAPI M(void *v) { (void)v; double x = 1.1, y = 2.2; uint64_t a = 1; while (!stop) { for (int i = 0; i < 20000; i++) { x = x * 1.0000001 + y; y = y * .9999999 + .1; a = a * 6364136223846793005ull + 1442695040888963407ull; a ^= a >> 13; } InterlockedAdd64(&total, 20000); } volatile double k = x + y + a; (void)k; return 0; }
int main(int c, char **v)
{
    int S = c > 1 ? atoi(v[1]) : 12;
    A = VirtualAlloc(0, BUF, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); B = VirtualAlloc(0, BUF, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); memset(A, 1, BUF); memset(B, 1, BUF);
    double t = now(); while (now() - t < .3) ghz(.05); printf("one busy core, where Windows puts it: %.2f GHz\neach core:", ghz(.3));
    for (int i = 0; i < 8; i++) { SetThreadAffinityMask(GetCurrentThread(), 1ull << i); Sleep(1); ghz(.25); printf(" %.2f", ghz(.15)); } puts(" GHz"); SetThreadAffinityMask(GetCurrentThread(), 0xFF);
    double b = now(); DWORD cpu = 0; double f = ghz(.002); printf("wake-up: first 2 ms %.2f GHz", f); Sleep(1500); for (int i = 0; i < 8; i++) { double g = ghz(.025); if (!i) cpu = GetCurrentProcessorNumber(); printf(" %.2f", g); } printf(" (each 25 ms after a pause, core %lu)\n", cpu); (void)b;
    printf("latency ns: 32K %.1f, 1M %.1f, 8M %.1f, 16M %.1f, 32M %.1f, 256M %.1f\n", lat(32 << 10), lat(1 << 20), lat(8 << 20), lat(16 << 20), lat(32 << 20), lat(BUF));
    printf("GB/s one core: read %.1f write %.1f copy %.1f; all: read %.1f write %.1f copy %.1f\n", bw(0, 1), bw(1, 1), bw(2, 1), bw(0, 8), bw(1, 8), bw(2, 8));
    HANDLE h[8]; for (int i = 0; i < 8; i++) h[i] = CreateThread(0, 0, M, 0, 0, 0); printf("all cores, per 2 s:"); LONG64 last = 0; for (int i = 0; i < S / 2; i++) { Sleep(2000); LONG64 n = total; printf(" %.0f", (n - last) / 2e6); last = n; } stop = 1; WaitForMultipleObjects(8, h, 1, 5000); puts(" M/s"); return 0; }
