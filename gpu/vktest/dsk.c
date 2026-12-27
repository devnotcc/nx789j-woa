// dsk [file MB]: sequential and random speed of the C: disk past Windows' cache, several requests at once
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static double now(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (double)c.QuadPart / f.QuadPart; }
static double run(HANDLE f, char *b, size_t total, DWORD bs, int qd, int wr, int rnd, double secs, double *lat)
{
    OVERLAPPED o[64] = {0}; HANDLE ev[64]; double t = now(), st[64], done = 0, sum = 0; unsigned long long at = 0, n = 0, r = 12345; int i;
    for (i = 0; i < qd; i++) { ev[i] = CreateEventW(0, 1, 0, 0); }
#define GO(i) do { r = r * 6364136223846793005ull + 1442695040888963407ull; unsigned long long p = rnd ? (r >> 20) % (total / bs) * bs : at % total; at += bs; memset(&o[i], 0, sizeof(o[i])); o[i].hEvent = ev[i]; o[i].Offset = (DWORD)p; o[i].OffsetHigh = (DWORD)(p >> 32); st[i] = now(); \
    if (!(wr ? WriteFile(f, b + (size_t)i * bs, bs, 0, &o[i]) : ReadFile(f, b + (size_t)i * bs, bs, 0, &o[i])) && GetLastError() != ERROR_IO_PENDING) { printf("error %lu\n", GetLastError()); return 0; } } while (0)
    for (i = 0; i < qd; i++) GO(i);
    while (now() - t < secs) { DWORD w = WaitForMultipleObjects(qd, ev, FALSE, 5000), g; if (w >= (DWORD)qd) { puts("stuck"); return 0; } if (!GetOverlappedResult(f, &o[w], &g, FALSE)) { printf("io error %lu\n", GetLastError()); return 0; } sum += now() - st[w]; done += g; n++; ResetEvent(ev[w]); GO(w); }
    double e = now() - t; for (i = 0; i < qd; i++) { DWORD g; GetOverlappedResult(f, &o[i], &g, TRUE); CloseHandle(ev[i]); } if (lat) *lat = sum / n * 1e6; return done / e;
}
int main(int c, char **v)
{
    size_t mb = c > 1 ? atoi(v[1]) : 1024, total = mb << 20; double l; char *b = VirtualAlloc(0, 32u << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); for (size_t i = 0; i < (32u << 20); i += 4) *(unsigned *)(b + i) = (unsigned)(i * 2654435761u);
    HANDLE f = CreateFileW(L"C:\\peach-stage1\\t\\dsk.tmp", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE, 0); if (f == INVALID_HANDLE_VALUE) { printf("open %lu\n", GetLastError()); return 1; }
    LARGE_INTEGER s; s.QuadPart = total; SetFilePointerEx(f, s, 0, 0); SetEndOfFile(f);
    double t = now(); OVERLAPPED o = {0}; for (size_t p = 0; p < total; p += 4 << 20) { o.Offset = (DWORD)p; o.OffsetHigh = (DWORD)(p >> 32); o.hEvent = 0; DWORD g; if (!WriteFile(f, b, 4 << 20, 0, &o) && GetLastError() == ERROR_IO_PENDING) GetOverlappedResult(f, &o, &g, TRUE); } printf("first write %.0f MB/s", mb / (now() - t) * 1.048576);
    printf("; 1 MB x8: read %.0f write %.0f MB/s", run(f, b, total, 1 << 20, 8, 0, 0, 2, 0) / 1e6, run(f, b, total, 1 << 20, 8, 1, 0, 2, 0) / 1e6);
    printf("; 1 MB x1: read %.0f", run(f, b, total, 1 << 20, 1, 0, 0, 1, 0) / 1e6);
    printf("; 4K x1: read %.1f MB/s", run(f, b, total, 4096, 1, 0, 1, 1.5, &l) / 1e6); printf(" (%.0f us)", l); printf(" write %.1f", run(f, b, total, 4096, 1, 1, 1, 1.5, &l) / 1e6); printf(" (%.0f us)", l);
    printf("; 4K x32: read %.1f write %.1f MB/s\n", run(f, b, total, 4096, 32, 0, 1, 1.5, 0) / 1e6, run(f, b, total, 4096, 32, 1, 1, 1.5, 0) / 1e6); return 0; }
