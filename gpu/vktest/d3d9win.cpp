// d3d9win <name> <seconds> <vsync> <w> <h>: Direct3D 9 window with a turning triangle; frames/s and a read-back check of the clear colour and the triangle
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
    int sec = c > 2 ? atoi(v[2]) : 4, vs = c > 3 ? atoi(v[3]) : 0, W = c > 4 ? atoi(v[4]) : 1280, H = c > 5 ? atoi(v[5]) : 720;
    WNDCLASSW k = {}; k.lpfnWndProc = P; k.hInstance = GetModuleHandleW(0); k.lpszClassName = L"d9"; RegisterClassW(&k);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"d9", L"d9", WS_POPUP | WS_VISIBLE, 0, 0, W, H, 0, 0, k.hInstance, 0);
    IDirect3D9 *d = Direct3DCreate9(D3D_SDK_VERSION); if (!d) { puts("no Direct3D 9"); return 1; }
    D3DADAPTER_IDENTIFIER9 id = {}; d->GetAdapterIdentifier(0, 0, &id); wchar_t mp[MAX_PATH]; GetModuleFileNameW(GetModuleHandleW(L"d3d9.dll"), mp, MAX_PATH);
    printf("%s, %ls\n", id.Description, mp);
    D3DPRESENT_PARAMETERS p = {}; p.BackBufferWidth = W; p.BackBufferHeight = H; p.BackBufferFormat = D3DFMT_X8R8G8B8; p.BackBufferCount = 1; p.SwapEffect = D3DSWAPEFFECT_DISCARD;
    p.hDeviceWindow = w; p.Windowed = TRUE; p.EnableAutoDepthStencil = TRUE; p.AutoDepthStencilFormat = D3DFMT_D24S8; p.PresentationInterval = vs ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9 *g; HRESULT r = d->CreateDevice(0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &p, &g); if (FAILED(r)) { printf("CreateDevice %lx\n", r); return 2; }
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); int n = 0, bad = 0, seen = 0; double t = 0;
    while (t < sec) {
        MSG m; while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        DWORD bg = D3DCOLOR_XRGB(n & 255, 40, 90); g->Clear(0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, bg, 1, 0); g->BeginScene();
        float cx = W / 2.f, cy = H / 2.f, R = H * .35f; V q[3]; for (int i = 0; i < 3; i++) { float an = (float)(t * 1.5 + i * 2.0944); q[i] = { cx + R * cosf(an), cy + R * sinf(an), .5f, 1, 0xFFFFFFFF }; }
        g->SetRenderState(D3DRS_LIGHTING, FALSE); g->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE); g->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE); g->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, q, sizeof(V)); g->EndScene();
        if (n % 500 == 3) {
            IDirect3DSurface9 *bb, *s; g->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb); g->CreateOffscreenPlainSurface(W, H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &s, 0); D3DLOCKED_RECT l;
            if (SUCCEEDED(g->GetRenderTargetData(bb, s)) && SUCCEEDED(s->LockRect(&l, 0, D3DLOCK_READONLY))) {
                DWORD o = ((DWORD *)l.pBits)[5] & 0xFFFFFF, i = ((DWORD *)((char *)l.pBits + (H / 2) * l.Pitch))[W / 2] & 0xFFFFFF; seen++; if (o != (bg & 0xFFFFFF) || i != 0xFFFFFF) { bad++; printf("wrong: %06lx for %06lx, middle %06lx\n", o, bg & 0xFFFFFF, i); }
                s->UnlockRect(); } else { bad++; puts("read-back failed"); }
            s->Release(); bb->Release(); }
        r = g->Present(0, 0, 0, 0); if (FAILED(r)) { printf("Present %lx\n", r); break; } n++; QueryPerformanceCounter(&b); t = (double)(b.QuadPart - a.QuadPart) / f.QuadPart; }
    printf("%d-bit %s: %.1f frames/s, %d checks, %d wrong\n", (int)sizeof(void *) * 8, v[1], n / t, seen, bad); return bad; }
