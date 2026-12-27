// Prints the GPU driver's state; with a number: every 0.5 s for that many seconds
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
int main(int c, char **v) {
    HANDLE h = CreateFileW(L"\\\\.\\nxgpu", GENERIC_READ | GENERIC_WRITE, 3, 0, OPEN_EXISTING, 0, 0); DWORD w[11] = { 0 }, n; double s = c > 1 ? atof(v[1]) : 0;
    if (h == INVALID_HANDLE_VALUE) { printf("no driver %lu\n", GetLastError()); return 1; }
    do { if (!DeviceIoControl(h, CTL_CODE(0x8A30, 0x800, 0, 3), w, 4, w, sizeof(w), &n, 0)) { printf("err %lu\n", GetLastError()); return 1; }
        printf("%lu MHz load %lu %% temp %.1f dead %lu jobs %lu\n", w[9], w[10], w[5] / 10.0, w[2], w[4]); fflush(stdout); if (s > 0) Sleep(500); s -= 0.5; } while (s > 0);
    return 0; }
