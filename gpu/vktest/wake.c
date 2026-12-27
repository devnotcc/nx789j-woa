// wake: how late does each core wake a sleeping thread?  wake <sleeps per core>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
int main(int c, char **v)
{
    int n = c > 1 ? atoi(v[1]) : 200, i, k; LARGE_INTEGER f, a, b; SYSTEM_INFO s;
    QueryPerformanceFrequency(&f); GetSystemInfo(&s);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    for (i = 0; i < (int)s.dwNumberOfProcessors; i++) {
        double sum = 0, mx = 0; int late = 0;
        HANDLE t = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
        SetThreadAffinityMask(GetCurrentThread(), (DWORD_PTR)1 << i);
        for (k = 0; k < n; k++) {
            LARGE_INTEGER d; d.QuadPart = -10000; double ms;
            QueryPerformanceCounter(&a); SetWaitableTimer(t, &d, 0, NULL, NULL, FALSE); WaitForSingleObject(t, INFINITE); QueryPerformanceCounter(&b);
            ms = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart; sum += ms; if (ms > mx) mx = ms; if (ms > 5) late++;
            if (sum > 8000) { k++; break; }
        }
        printf("core %d: 1 ms sleep took %.2f ms on average, longest %.1f, %d of %d over 5 ms\n", i, sum / k, mx, late, k); fflush(stdout);
        CloseHandle(t);
    }
    return 0;
}
