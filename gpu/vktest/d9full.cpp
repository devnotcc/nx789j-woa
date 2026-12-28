// d9full <seconds> <width> <height> <interval> <samples> [alt]: Direct3D 9 full screen; turning triangle on changing ground, checks, frame times; alt = leaves and comes back once (Reset)
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
struct V { float x, y, z, w; DWORD c; };
static LRESULT CALLBACK P(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }
int main(int c, char **v)
{
    setvbuf(stdout, 0, _IONBF, 0);
    int sec = c > 1 ? atoi(v[1]) : 5, W = c > 2 ? atoi(v[2]) : 0, H = c > 3 ? atoi(v[3]) : 0, iv = c > 4 ? atoi(v[4]) : 0, ms = c > 5 ? atoi(v[5]) : 0, alt = c > 6;
    WNDCLASSW k = {}; k.lpfnWndProc = P; k.hInstance = GetModuleHandleW(0); k.lpszClassName = L"d9f"; RegisterClassW(&k);
    IDirect3D9 *d = Direct3DCreate9(D3D_SDK_VERSION); if (!d) return 1;
    D3DDISPLAYMODE m; d->GetAdapterDisplayMode(0, &m); if (!W) { W = m.Width; H = m.Height; } printf("desktop %ux%u %u Hz, asked %dx%d\n", m.Width, m.Height, m.RefreshRate, W, H);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"d9f", L"d9f", WS_POPUP | WS_VISIBLE, 0, 0, W, H, 0, 0, k.hInstance, 0); keybd_event(VK_MENU, 0, 0, 0); SetForegroundWindow(w); keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0); for (int i = 0; i < 30; i++) { MSG q; while (PeekMessageW(&q, 0, 0, 0, PM_REMOVE)) DispatchMessageW(&q); if (GetForegroundWindow() == w) break; Sleep(50); SetForegroundWindow(w); } printf("focus %s\n", GetForegroundWindow() == w ? "yes" : "NO");
    D3DPRESENT_PARAMETERS p = {}; p.BackBufferWidth = W; p.BackBufferHeight = H; p.BackBufferFormat = D3DFMT_X8R8G8B8; p.BackBufferCount = 1; p.SwapEffect = D3DSWAPEFFECT_DISCARD; p.hDeviceWindow = w; p.Windowed = FALSE;
    p.MultiSampleType = (D3DMULTISAMPLE_TYPE)ms; p.EnableAutoDepthStencil = TRUE; p.AutoDepthStencilFormat = D3DFMT_D24S8; p.PresentationInterval = iv ? iv : D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9 *g = 0; HRESULT r = d->CreateDevice(0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &p, &g); printf("device %lx\n", r); if (FAILED(r)) return 2;
    LARGE_INTEGER f, a, b, l; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); l = a; double t = 0, worst = 0; int n = 0, bad = 0, seen = 0;
    while (t < sec) { MSG q; while (PeekMessageW(&q, 0, 0, 0, PM_REMOVE)) DispatchMessageW(&q);
        DWORD bg = 0xFF000000 | (n * 5 & 255) << 16 | (n * 3 & 255) << 8 | (n & 255); g->Clear(0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, bg, 1, 0); g->BeginScene();
        float x = W / 2.f, y = H / 2.f, R = H / 3.f; V u[3]; for (int i = 0; i < 3; i++) { float z = n * .01f + i * 2.0944f; u[i] = { x + R * sinf(z), y - R * cosf(z), .5f, 1, 0xFFFFFFFF }; }
        g->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE); g->SetRenderState(D3DRS_LIGHTING, FALSE); g->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE); g->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, u, sizeof(V));
        g->EndScene();
        if (n % 60 == 7) { IDirect3DSurface9 *s = 0, *o = 0, *x2 = 0; g->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &s); D3DSURFACE_DESC e; s->GetDesc(&e); IDirect3DSurface9 *from = s;
            if (ms) { g->CreateRenderTarget(W, H, e.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &x2, 0); g->StretchRect(s, 0, x2, 0, D3DTEXF_NONE); from = x2; }
            r = g->CreateOffscreenPlainSurface(W, H, e.Format, D3DPOOL_SYSTEMMEM, &o, 0); if (!r) r = g->GetRenderTargetData(from, o); D3DLOCKED_RECT q2; if (!r) r = o->LockRect(&q2, 0, D3DLOCK_READONLY);
            if (r) { printf("read back %lx\n", r); bad++; } else { DWORD o1 = ((DWORD *)q2.pBits)[5] & 0xFFFFFF, mid = ((DWORD *)((char *)q2.pBits + H / 2 * q2.Pitch))[W / 2] & 0xFFFFFF; seen++; if (o1 != (bg & 0xFFFFFF) || mid != 0xFFFFFF) { bad++; if (bad < 5) printf("wrong %06lx for %06lx, middle %06lx\n", o1, bg & 0xFFFFFF, mid); } o->UnlockRect(); }
            if (o) o->Release(); if (x2) x2->Release(); s->Release(); }
        r = g->Present(0, 0, 0, 0); n++;
        if (r == D3DERR_DEVICELOST || r == D3DERR_DEVICENOTRESET) { HRESULT z = g->TestCooperativeLevel(); if (z == D3DERR_DEVICENOTRESET) printf("reset %lx\n", g->Reset(&p)); else Sleep(50); } else if (FAILED(r)) { printf("present %lx\n", r); break; }
        if (alt && n == 200) { p.BackBufferWidth = 1280; p.BackBufferHeight = 720; printf("reset to 1280x720: %lx\n", r = g->Reset(&p)); W = 1280; H = 720; if (r) break; }
        QueryPerformanceCounter(&b); double z = (double)(b.QuadPart - l.QuadPart) * 1000 / f.QuadPart; if (n > 60 && z > worst) worst = z; l = b; t = (double)(b.QuadPart - a.QuadPart) / f.QuadPart; }
    printf("%d-bit %dx%d: %.1f frames/s, longest %.1f ms, %d checks, %d wrong\n", (int)sizeof(void *) * 8, W, H, n / t, worst, seen, bad); g->Release(); d->Release(); puts("end"); return bad; }
