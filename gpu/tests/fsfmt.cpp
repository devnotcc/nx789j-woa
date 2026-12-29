// Full screen in every picture format and several resolutions, as games do it (true full screen, not a big window).
// With NX_SCANPIC=<file> set (test switch of nxd3d) it checks the picture the panel gets instead of Windows' screenshot.
// usage: fsfmt [ms per step] [first format 0-3] [last format]   Right: modes in every format, full screen reached, the four colours in the right corners.
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }
static void pump(int ms) { DWORD t = GetTickCount(); MSG m; do { while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } Sleep(2); } while ((int)(GetTickCount() - t) < ms); }
static bool near_(int a, int b) { return abs(a - b) <= 6; }
int main(int c, char **v)
{
    int hold = c > 1 ? atoi(v[1]) : 1200, f0 = c > 2 ? atoi(v[2]) : 0, f1 = c > 3 ? atoi(v[3]) : 3, good = 0, bad = 0;
    SetProcessDPIAware();
    WNDCLASSA wc = {}; wc.lpfnWndProc = wp; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "fsfmt"; RegisterClassA(&wc);
    struct { DXGI_FORMAT f; const char *n; } F[] = { { DXGI_FORMAT_R8G8B8A8_UNORM, "RGBA8" }, { DXGI_FORMAT_B8G8R8A8_UNORM, "BGRA8" }, { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, "RGBA8 srgb" }, { DXGI_FORMAT_R10G10B10A2_UNORM, "RGB10A2" } };
    struct { int w, h; } R[] = { { 0, 0 }, { 1280, 960 }, { 640, 480 }, { 1920, 1080 }, { 1280, 1024 } };
    for (int xi = f0; xi <= f1; xi++) for (int flip = 0; flip < 2; flip++) {
        auto &x = F[xi];
        if (flip && x.f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) continue;       // Windows does not allow that one
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        HWND w = CreateWindowExA(0, "fsfmt", "fsfmt", WS_POPUP | WS_VISIBLE, 0, 0, sw, sh, 0, 0, wc.hInstance, 0);
        for (int i = 0; i < 20 && GetForegroundWindow() != w; i++) { keybd_event(VK_MENU, 0, 0, 0); SetForegroundWindow(w); keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0); pump(50); }
        if (GetForegroundWindow() != w) printf("not in front\n");
        DXGI_SWAP_CHAIN_DESC d = {}; d.BufferDesc.Width = sw; d.BufferDesc.Height = sh; d.BufferDesc.Format = x.f; d.SampleDesc.Count = 1; d.BufferCount = 2;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.OutputWindow = w; d.Windowed = TRUE; d.SwapEffect = flip ? DXGI_SWAP_EFFECT_FLIP_DISCARD : DXGI_SWAP_EFFECT_DISCARD; d.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
        IDXGISwapChain *s = 0; ID3D11Device *D = 0; ID3D11DeviceContext *C = 0; ID3D11DeviceContext1 *C1 = 0; IDXGIOutput *o = 0;
        HRESULT hr = D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, 7, &d, &s, &D, 0, &C);
        if (FAILED(hr)) { printf("%s flip %d: swap chain %08lx\n", x.n, flip, hr); bad++; DestroyWindow(w); continue; }
        C->QueryInterface(__uuidof(C1), (void **)&C1); s->GetContainingOutput(&o);
        UINT nm = 0; o->GetDisplayModeList(x.f, 0, &nm, 0);
        for (auto &r : R) {
            DXGI_MODE_DESC want = { (UINT)(r.w ? r.w : sw), (UINT)(r.h ? r.h : sh), { 0, 0 }, x.f }, got = {};
            HRESULT hm = o->FindClosestMatchingMode(&want, &got, D), h1 = s->ResizeTarget(&got), h2, h3; BOOL fs = FALSE;
            pump(50); h2 = s->SetFullscreenState(TRUE, 0); pump(50); s->ResizeTarget(&got); pump(50);
            C->ClearState(); C->Flush();
            h3 = s->ResizeBuffers(2, 0, 0, DXGI_FORMAT_UNKNOWN, d.Flags); s->GetFullscreenState(&fs, 0);
            DXGI_SWAP_CHAIN_DESC e = {}; s->GetDesc(&e); RECT cr = {}; GetClientRect(w, &cr);
            DWORD t = GetTickCount(); int n = 0, ok = 0, all = 0; HRESULT hv = 0, hp = 0; char say[200] = "";
            while ((int)(GetTickCount() - t) < hold && SUCCEEDED(hv) && SUCCEEDED(hp)) {
                ID3D11Texture2D *b = 0; ID3D11RenderTargetView *a = 0, *g = 0; s->GetBuffer(0, __uuidof(b), (void **)&b);
                bool is8 = x.f == DXGI_FORMAT_R8G8B8A8_UNORM || x.f == DXGI_FORMAT_B8G8R8A8_UNORM;
                D3D11_RENDER_TARGET_VIEW_DESC vd = {}; vd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D; vd.Format = x.f;
                hv = D->CreateRenderTargetView(b, &vd, &a);         // with the format named, as CS2 does
                if (is8 && SUCCEEDED(hv)) { vd.Format = x.f == DXGI_FORMAT_R8G8B8A8_UNORM ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; hv = D->CreateRenderTargetView(b, &vd, &g); }
                if (SUCCEEDED(hv)) {
                    int W = e.BufferDesc.Width, H = e.BufferDesc.Height;
                    D3D11_RECT q[4] = { { 0, 0, W / 2, H / 2 }, { W / 2, 0, W, H / 2 }, { 0, H / 2, W / 2, H }, { W / 2, H / 2, W, H } };
                    static const float col[4][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 }, { .2140f, .2140f, .2140f, 1 } };   // the last is 128 through an srgb view
                    for (int i = 0; i < 4; i++) C1->ClearView(i == 3 && g ? g : a, col[i], &q[i], 1);
                }
                if (a) a->Release(); if (g) g->Release(); if (b) b->Release();
                hp = s->Present(1, 0); n++; pump(1);
            }
            if (fs) {
                HDC dc = GetDC(0); int X = GetSystemMetrics(SM_CXSCREEN), Y = GetSystemMetrics(SM_CYSCREEN); HDC m = CreateCompatibleDC(dc); HBITMAP bm = CreateCompatibleBitmap(dc, X, Y); SelectObject(m, bm);
                BitBlt(m, 0, 0, X, Y, dc, 0, 0, SRCCOPY); int last = x.f == DXGI_FORMAT_R10G10B10A2_UNORM ? 55 : 128;
                int ex[4][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { last, last, last } };
                for (int i = 0; i < 4; i++) { COLORREF p = GetPixel(m, X / 4 + (i & 1) * X / 2, Y / 4 + (i >> 1) * Y / 2); all++;
                    if (near_(GetRValue(p), ex[i][0]) && near_(GetGValue(p), ex[i][1]) && near_(GetBValue(p), ex[i][2])) ok++; sprintf(say + strlen(say), " %02x%02x%02x", GetRValue(p), GetGValue(p), GetBValue(p)); }
                DeleteObject(bm); DeleteDC(m); ReleaseDC(0, dc);
            }
            const char *pic = getenv("NX_SCANPIC"); static int perm[4] = { -1, -1, -1, -1 };
            FILE *pf = pic && fs ? fopen(pic, "rb") : 0;
            if (pf) {
                int pw = 0, ph = 0; fscanf(pf, "P6 %d %d 255", &pw, &ph); fgetc(pf); std::vector<unsigned char> px(pw * ph * 3); bool full = fread(px.data(), 1, px.size(), pf) == px.size(); fclose(pf); DeleteFileA(pic);
                int last = x.f == DXGI_FORMAT_R10G10B10A2_UNORM ? 55 : 128, ex[4][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { last, last, last } }; ok = 0; strcpy(say, "");
                for (int i = 0; full && i < 4; i++) { int X = (i & 1) ? pw - 4 : 3, Y = (i >> 1) ? ph - 4 : 3; unsigned char *p = &px[(Y * pw + X) * 3]; int k = -1;       // the very corners: nothing left black
                    for (int j = 0; j < 4; j++) if (near_(p[2], ex[j][0]) && near_(p[1], ex[j][1]) && near_(p[0], ex[j][2])) k = j;
                    if (perm[i] < 0) perm[i] = k; if (k >= 0 && k == perm[i]) ok++; sprintf(say + strlen(say), " %02x%02x%02x", p[2], p[1], p[0]); }
                sprintf(say + strlen(say), " (panel %dx%d, turned %d%d%d%d)", pw, ph, perm[0], perm[1], perm[2], perm[3]);
            } else if (pic) { ok = 0; strcat(say, " no panel picture"); }
            bool fine = nm && fs && SUCCEEDED(hv) && SUCCEEDED(hp) && got.Width && got.Format == x.f && ok == 4 && SUCCEEDED(h3); fine ? good++ : bad++;
            printf("%s %-10s flip %d %4ux%-4u: %u modes, mode %08lx %ux%u f%d, target %08lx full %08lx/%d resize %08lx buffers %ux%u client %ldx%ld view %08lx present %08lx, %d pictures, seen%s\n", fine ? "ok " : "BAD", x.n, flip, want.Width, want.Height, nm, hm,
                   got.Width, got.Height, got.Format, h1, h2, fs, h3, e.BufferDesc.Width, e.BufferDesc.Height, cr.right, cr.bottom, hv, hp, n, say); fflush(stdout);
        }
        s->SetFullscreenState(FALSE, 0); pump(100); C->ClearState(); C1->Release(); o->Release(); s->Release(); C->Release(); D->Release(); DestroyWindow(w); pump(200);
    }
    printf("%d good, %d bad\n", good, bad); return bad != 0;
}
