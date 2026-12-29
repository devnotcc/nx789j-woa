// The old copying swap chain (what CS2 uses) in a window: does the device survive?  usage: winblt [w h] [effect 0-4] [format] [buffers]
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }
int main(int c, char **v)
{
    int W = c > 1 ? atoi(v[1]) : 800, H = c > 2 ? atoi(v[2]) : 600; SetProcessDPIAware();
    WNDCLASSA wc = {}; wc.lpfnWndProc = wp; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "winblt"; RegisterClassA(&wc);
    HWND w = CreateWindowExA(WS_EX_TOPMOST, "winblt", "winblt", WS_POPUP | WS_VISIBLE, 100, 100, W, H, 0, 0, wc.hInstance, 0);
    DXGI_SWAP_CHAIN_DESC d = {}; d.BufferDesc.Width = W; d.BufferDesc.Height = H; d.BufferDesc.Format = (DXGI_FORMAT)(c > 4 ? atoi(v[4]) : 28); d.SampleDesc.Count = 1; d.BufferCount = c > 5 ? atoi(v[5]) : 2;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.OutputWindow = w; d.Windowed = TRUE; d.SwapEffect = (DXGI_SWAP_EFFECT)(c > 3 ? atoi(v[3]) : 0);
    IDXGISwapChain *s; ID3D11Device *D; ID3D11DeviceContext *C; HRESULT hr = D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, 7, &d, &s, &D, 0, &C);
    if (FAILED(hr)) { printf("swap chain %08lx\n", hr); return 1; }
    int n = 0; DWORD t = GetTickCount(); while (SUCCEEDED(hr) && GetTickCount() - t < 1500) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
        ID3D11Texture2D *b; ID3D11RenderTargetView *a = 0; float col[4] = { 1, .5f, 0, 1 }; s->GetBuffer(0, __uuidof(b), (void **)&b); hr = D->CreateRenderTargetView(b, 0, &a);
        if (SUCCEEDED(hr)) { C->ClearRenderTargetView(a, col); hr = s->Present(1, 0); n++; a->Release(); } b->Release(); }
    HDC dc = GetDC(0); COLORREF p = GetPixel(dc, 100 + W / 2, 100 + H / 2); ReleaseDC(0, dc);
    printf("%s effect %d format %d %dx%d: %d pictures, last %08lx, device %08lx, seen %06lx\n", SUCCEEDED(hr) && (p & 0xFF) == 255 ? "ok " : "BAD", d.SwapEffect, d.BufferDesc.Format, W, H, n, hr, D->GetDeviceRemovedReason(), p); return 0;
}
