// d9caps: what Windows' Direct3D 9 says the driver can do, then devices of several kinds
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
int main()
{
    setvbuf(stdout, 0, _IONBF, 0);
    IDirect3D9 *d = Direct3DCreate9(D3D_SDK_VERSION); if (!d) { puts("no Direct3D 9"); return 1; }
    D3DCAPS9 c = {}; printf("caps %lx: dev %lx vs %lx ps %lx max %lux%lu rts %lu\n", d->GetDeviceCaps(0, D3DDEVTYPE_HAL, &c), c.DevCaps, c.VertexShaderVersion, c.PixelShaderVersion, c.MaxTextureWidth, c.MaxTextureHeight, c.NumSimultaneousRTs);
    printf("modes %u, type window %lx full %lx\n", d->GetAdapterModeCount(0, D3DFMT_X8R8G8B8), d->CheckDeviceType(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DFMT_X8R8G8B8, TRUE), d->CheckDeviceType(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DFMT_X8R8G8B8, FALSE));
    DWORD f[] = { 21, 22, 23, 25, 26, 31, 35, 36, 60, 70, 71, 73, 75, 77, 79, 80, 82, 83, 84, 113, 114, 116, '1TXD', '3TXD', '5TXD', 'ZTNI', 'LLUN' };
    for (DWORD x : f) { printf("%08lx:", x); struct { DWORD u; D3DRESOURCETYPE t; } u[] = { {0, D3DRTYPE_TEXTURE}, {0, D3DRTYPE_CUBETEXTURE}, {0, D3DRTYPE_SURFACE}, {1, D3DRTYPE_SURFACE}, {1, D3DRTYPE_TEXTURE}, {2, D3DRTYPE_SURFACE}, {0x20000, D3DRTYPE_TEXTURE}, {0x80001, D3DRTYPE_TEXTURE} };
        for (auto &q : u) printf(" %s", d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, q.u, q.t, (D3DFORMAT)x) ? "-" : "+"); DWORD l = 9; printf(" ms4 %lx", d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, (D3DFORMAT)x, TRUE, D3DMULTISAMPLE_4_SAMPLES, &l)); printf(" depth %lx\n", d->CheckDepthStencilMatch(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DFMT_X8R8G8B8, (D3DFORMAT)x)); }
    HWND w = CreateWindowExW(0, L"static", L"d9", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
    for (int i = 0; i < 4; i++) { D3DPRESENT_PARAMETERS p = {}; p.BackBufferWidth = 640; p.BackBufferHeight = 480; p.BackBufferFormat = D3DFMT_X8R8G8B8; p.BackBufferCount = 1; p.SwapEffect = i & 2 ? D3DSWAPEFFECT_COPY : D3DSWAPEFFECT_DISCARD; p.hDeviceWindow = w; p.Windowed = TRUE;
        p.EnableAutoDepthStencil = i & 1; p.AutoDepthStencilFormat = D3DFMT_D24S8; IDirect3DDevice9 *g = 0; HRESULT r = d->CreateDevice(0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &p, &g); printf("device %d: %lx\n", i, r); if (g) { printf(" present %lx\n", g->Present(0, 0, 0, 0)); g->Release(); } }
}
