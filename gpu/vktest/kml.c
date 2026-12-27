// The kernel's own list of screen modes, with the reason why a mode is hidden. Reads only.
#include <windows.h>
#include <stdio.h>
typedef struct { HDC hDc; UINT hAdapter; LUID luid; UINT src; } OPEN;
typedef struct { UINT w, h, fmt, ihz, num, den, slo, orient, fixed, flags, f2; } MODE;
typedef struct { UINT hAdapter, src; MODE *list; UINT n; } GML;
int main(void) {
    HMODULE g = LoadLibraryA("gdi32.dll"); LONG (WINAPI *op)(OPEN *) = (void *)GetProcAddress(g, "D3DKMTOpenAdapterFromHdc"); LONG (WINAPI *gm)(GML *) = (void *)GetProcAddress(g, "D3DKMTGetDisplayModeList");
    OPEN o = { CreateDCA("\\\\.\\DISPLAY1", NULL, NULL, NULL) }; printf("open %08lx adapter %x source %u\n", op(&o), o.hAdapter, o.src);
    GML q = { o.hAdapter, o.src }; LONG r = gm(&q); printf("list %08lx: %u modes\n", r, q.n); static MODE m[20000]; q.list = m; if (q.n > 20000) q.n = 20000; r = gm(&q);
    for (UINT i = 0; i < q.n; i++) printf("%ux%u fmt %u hz %u %u/%u slo %u orient %u fixed %u flags %x: %s%s reason %u\n", m[i].w, m[i].h, m[i].fmt, m[i].ihz, m[i].num, m[i].den, m[i].slo, m[i].orient, m[i].fixed, m[i].flags, m[i].flags & 1 ? "fits monitor" : "NOT ok for monitor", m[i].flags & 2 ? " rounded" : "", m[i].f2 & 15), printf("   more flags %x\n", m[i].f2 >> 4);
    printf("bits %d planes %d horz %d vert %d\n", GetDeviceCaps(o.hDc, BITSPIXEL), GetDeviceCaps(o.hDc, PLANES), GetDeviceCaps(o.hDc, HORZRES), GetDeviceCaps(o.hDc, VERTRES)); return 0; }
