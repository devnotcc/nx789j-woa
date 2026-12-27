// Which detail of the active screen configuration does Windows' strict check refuse? Only checks, changes nothing.
#include <windows.h>
#include <stdio.h>
static DISPLAYCONFIG_PATH_INFO p[8]; static DISPLAYCONFIG_MODE_INFO m[16];
static LONG chk(DISPLAYCONFIG_PATH_INFO *pp, DISPLAYCONFIG_MODE_INFO *mm, UINT nm, UINT f) { return SetDisplayConfig(1, pp, nm, mm, SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VALIDATE | f); }
int main(void) {
    UINT np = 8, nm = 16; LONG r = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p, &nm, m, NULL); printf("query %ld paths %u modes %u\n", r, np, nm);
    DISPLAYCONFIG_PATH_TARGET_INFO *t = &p[0].targetInfo; printf("path flags %x tech %d rot %d scaling %d refresh %u/%u order %d status %x src %u tgt %u\n", p[0].flags, t->outputTechnology, t->rotation, t->scaling, t->refreshRate.Numerator, t->refreshRate.Denominator, t->scanLineOrdering, t->statusFlags, p[0].sourceInfo.modeInfoIdx, t->modeInfoIdx);
    int ti = -1, si = -1;
    for (UINT i = 0; i < nm; i++) if (m[i].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) { ti = i; DISPLAYCONFIG_VIDEO_SIGNAL_INFO *v = &m[i].targetMode.targetVideoSignalInfo;
        printf("target: pixel %llu h %u/%u v %u/%u active %ux%u total %ux%u std %u order %d\n", (unsigned long long)v->pixelRate, v->hSyncFreq.Numerator, v->hSyncFreq.Denominator, v->vSyncFreq.Numerator, v->vSyncFreq.Denominator, v->activeSize.cx, v->activeSize.cy, v->totalSize.cx, v->totalSize.cy, v->videoStandard, v->scanLineOrdering); }
      else if (m[i].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) { si = i; printf("source: %ux%u fmt %d at %ld,%ld\n", m[i].sourceMode.width, m[i].sourceMode.height, m[i].sourceMode.pixelFormat, m[i].sourceMode.position.x, m[i].sourceMode.position.y); }
    printf("as it is: %ld, with changes allowed %ld\n", chk(p, m, nm, 0), chk(p, m, nm, SDC_ALLOW_CHANGES));
    for (int s = 1; s <= 128; s = s == 5 ? 128 : s + 1) { DISPLAYCONFIG_PATH_INFO q = p[0]; q.targetInfo.scaling = s; printf("scaling %d: %ld; ", s, chk(&q, m, nm, 0)); }
    { DISPLAYCONFIG_PATH_INFO q = p[0]; q.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID; printf("\nno target mode: %ld\n", chk(&q, m, nm, 0)); }
    { DISPLAYCONFIG_PATH_INFO q = p[0]; q.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID; printf("no source mode: %ld\n", chk(&q, m, nm, 0)); }
    { DISPLAYCONFIG_MODE_INFO n[16]; memcpy(n, m, sizeof(n)); if (ti >= 0) { n[ti].targetMode.targetVideoSignalInfo.videoStandard = 255; printf("std 255: %ld\n", chk(p, n, nm, 0)); n[ti].targetMode.targetVideoSignalInfo.videoStandard = 0; printf("std 0: %ld\n", chk(p, n, nm, 0)); } }
    DEVMODEA d = { .dmSize = sizeof(d) }; for (DWORD i = 0; EnumDisplaySettingsA(NULL, i, &d); i++) printf("mode %lu: %lux%lu %lu bpp %lu Hz orient %lu fixed %lu flags %lx\n", i, d.dmPelsWidth, d.dmPelsHeight, d.dmBitsPerPel, d.dmDisplayFrequency, d.dmDisplayOrientation, d.dmDisplayFixedOutput, d.dmFields);
    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &d); printf("now: %lux%lu %lu Hz orient %lu fixed %lu; test %ld", d.dmPelsWidth, d.dmPelsHeight, d.dmDisplayFrequency, d.dmDisplayOrientation, d.dmDisplayFixedOutput, ChangeDisplaySettingsExA(NULL, &d, NULL, CDS_TEST, NULL));
    d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT; printf(" size only %ld", ChangeDisplaySettingsExA(NULL, &d, NULL, CDS_TEST, NULL)); d.dmFields |= DM_DISPLAYFREQUENCY; d.dmDisplayFrequency = 60; printf(" 60 Hz %ld\n", ChangeDisplaySettingsExA(NULL, &d, NULL, CDS_TEST, NULL));
    return 0; }
