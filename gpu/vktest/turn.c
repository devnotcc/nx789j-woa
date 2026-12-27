// Screen direction. usage: turn <0|1|2|3> [Hz] | turn list
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0); SetProcessDPIAware();
    if (argc < 2 || !strcmp(argv[1], "list")) {
        DEVMODEW m = { .dmSize = sizeof(m) };
        for (int fl = 0; fl <= 6; fl += 2) for (int i = 0; EnumDisplaySettingsExW(0, i, &m, fl); i++) printf("flags %d: %lux%lu %lu Hz %lu bit direction %lu fixed %lu\n", fl, m.dmPelsWidth, m.dmPelsHeight, m.dmDisplayFrequency, m.dmBitsPerPel, m.dmDisplayOrientation, m.dmDisplayFixedOutput);
        return 0;
    }
    int to = atoi(argv[1]), hz = argc > 2 ? atoi(argv[2]) : 0;
    UINT32 np = 0, nm = 0; LONG r;
    DISPLAYCONFIG_PATH_INFO p[8]; DISPLAYCONFIG_MODE_INFO m[16]; np = 8; nm = 16;
    r = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p, &nm, m, 0);
    printf("query %ld paths %u modes %u\n", r, np, nm); if (r || !np) return 1;
    DISPLAYCONFIG_SOURCE_MODE *s = &m[p[0].sourceInfo.modeInfoIdx].sourceMode;
    printf("now %ux%u rotation %d scaling %d %u/%u Hz\n", s->width, s->height, p[0].targetInfo.rotation, p[0].targetInfo.scaling, p[0].targetInfo.refreshRate.Numerator, p[0].targetInfo.refreshRate.Denominator);
    if (((p[0].targetInfo.rotation - 1) ^ to) & 1) { UINT32 t = s->width; s->width = s->height; s->height = t; }
    p[0].targetInfo.rotation = (DISPLAYCONFIG_ROTATION)(to + 1);
    if (hz) { p[0].targetInfo.refreshRate.Numerator = hz; p[0].targetInfo.refreshRate.Denominator = 1; p[0].targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID; }
    static const UINT32 fl[] = { SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VALIDATE, SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VALIDATE | SDC_ALLOW_CHANGES, SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_APPLY | SDC_ALLOW_CHANGES | SDC_SAVE_TO_DATABASE };
    for (int i = 0; i < 3; i++) printf("step %d: %ld\n", i, r = SetDisplayConfig(np, p, nm, m, fl[i]));
    np = 8; nm = 16; QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p, &nm, m, 0); s = &m[p[0].sourceInfo.modeInfoIdx].sourceMode;
    printf("now %ux%u rotation %d\n", s->width, s->height, p[0].targetInfo.rotation);
    return r;
}
