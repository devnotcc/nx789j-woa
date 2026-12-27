// disk <seconds>: writes and reads a 256 MB file past Windows' cache, checks it, prints speed and the longest access
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
int main(int c, char **v)
{
    enum { N = 1 << 20, B = 256 }; double s = c > 1 ? atof(v[1]) : 60, t0 = ms(), mx = 0, tot = 0; int bad = 0, fail = 0; unsigned round = 0;
    unsigned *b = VirtualAlloc(0, N, MEM_COMMIT, PAGE_READWRITE); const char *f = "C:\\peach-stage1\\t\\disk.tmp";
    while (ms() - t0 < s * 1000) {
        round++;
        for (int rd = 0; rd < 2; rd++) {
            HANDLE h = CreateFileA(f, rd ? GENERIC_READ : GENERIC_WRITE, 0, 0, rd ? OPEN_EXISTING : CREATE_ALWAYS, FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH, 0);
            if (h == INVALID_HANDLE_VALUE) { printf("open failed %lu\n", GetLastError()); return 1; }
            for (int k = 0; k < B; k++) {
                DWORD n = 0; if (!rd) for (int i = 0; i < N / 4; i++) b[i] = i * 2654435761u ^ k * 77777u ^ round;
                double a = ms(); BOOL ok = rd ? ReadFile(h, b, N, &n, 0) : WriteFile(h, b, N, &n, 0); a = ms() - a; if (a > mx) mx = a;
                if (!ok || n != N) fail++; else tot++;
                if (rd) for (int i = 0; i < N / 4; i += 61) if (b[i] != (i * 2654435761u ^ k * 77777u ^ round)) { bad++; break; }
            }
            CloseHandle(h);
        }
        Sleep(500);
    }
    DeleteFileA(f); printf("disk: %u rounds, %.0f MB/s, longest access %.0f ms, failed %d, wrong %d\n", round, tot / ((ms() - t0) / 1000), mx, fail, bad); return 0;
}
