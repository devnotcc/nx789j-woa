#include <windows.h>
#include <stdio.h>
int main(void) {
    SetProcessDPIAware(); DISPLAY_DEVICEA a = { .cb = sizeof(a) };
    for (DWORD i = 0; EnumDisplayDevicesA(NULL, i, &a, 0); i++) { if (!(a.StateFlags & 1)) continue; printf("%s %s flags %lx\n", a.DeviceName, a.DeviceString, a.StateFlags);
        DISPLAY_DEVICEA b = { .cb = sizeof(b) }; for (DWORD j = 0; EnumDisplayDevicesA(a.DeviceName, j, &b, 0); j++) printf("  monitor %s %s flags %lx %s\n", b.DeviceName, b.DeviceString, b.StateFlags, b.DeviceID);
        for (int f = 0; f < 8; f += 2) { int n = 0; DEVMODEA d = { .dmSize = sizeof(d) }; SetLastError(0); for (DWORD k = 0; EnumDisplaySettingsExA(a.DeviceName, k, &d, f); k++) if (n++ < 12) printf("  f%d %lux%lu %lubpp %luHz o%lu fo%lu fl%lx fields %lx\n", f, d.dmPelsWidth, d.dmPelsHeight, d.dmBitsPerPel, d.dmDisplayFrequency, d.dmDisplayOrientation, d.dmDisplayFixedOutput, d.dmDisplayFlags, d.dmFields); printf("  flags %d: %d modes, error %lu\n", f, n, GetLastError()); }
        DEVMODEA d = { .dmSize = sizeof(d) }; printf("  registry %d: ", EnumDisplaySettingsExA(a.DeviceName, ENUM_REGISTRY_SETTINGS, &d, 0)); printf("%lux%lu %lu\n", d.dmPelsWidth, d.dmPelsHeight, d.dmDisplayFrequency); }
    return 0; }
