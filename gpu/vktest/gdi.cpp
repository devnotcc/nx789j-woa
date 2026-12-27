// GDI drawing into a Direct3D picture, and the other way round: the CPU must see finished pictures. Prints wrong pixels per 200 rounds.
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
int main() {
    ID3D11Device *d = 0; ID3D11DeviceContext *c = 0; D3D_FEATURE_LEVEL fl;
    HRESULT h = D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, 0, 0, D3D11_SDK_VERSION, &d, &fl, &c);
    if (FAILED(h)) { printf("device %08lx\n", h); return 1; }
    D3D11_TEXTURE2D_DESC t = { 1024, 1024, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_GDI_COMPATIBLE };
    ID3D11Texture2D *x = 0; h = d->CreateTexture2D(&t, 0, &x); if (FAILED(h)) { printf("texture %08lx\n", h); return 1; }
    ID3D11RenderTargetView *v; d->CreateRenderTargetView(x, 0, &v); IDXGISurface1 *s; x->QueryInterface(__uuidof(IDXGISurface1), (void **)&s);
    D3D11_TEXTURE2D_DESC u = t; u.Usage = D3D11_USAGE_STAGING; u.BindFlags = 0; u.MiscFlags = 0; u.CPUAccessFlags = D3D11_CPU_ACCESS_READ; ID3D11Texture2D *r; d->CreateTexture2D(&u, 0, &r);
    int bad = 0, bad2 = 0, fail = 0;
    for (int i = 0; i < 200; i++) {
        int k = (i * 37) & 255; float f[4] = { k / 255.f, 0.5f, 1, 1 }; for (int j = 0; j < 20; j++) { float g[4] = { 0, 0, 0, 1 }; c->ClearRenderTargetView(v, g); c->ClearRenderTargetView(v, f); }
        c->OMSetRenderTargets(0, 0, 0); HDC dc; h = s->GetDC(FALSE, &dc); if (FAILED(h)) { if (!fail++) printf("GetDC %08lx\n", h); continue; }
        COLORREF a = GetPixel(dc, 5, 5), b = GetPixel(dc, 1020, 1020); if (GetRValue(a) != k || GetRValue(b) != k) { if (!bad++) printf("round %d: GDI sees %06lx %06lx, want red %02x\n", i, a, b, k); }
        RECT q = { 100, 100, 300, 300 }; HBRUSH br = CreateSolidBrush(RGB(1, i, 2)); FillRect(dc, &q, br); DeleteObject(br); s->ReleaseDC(0);
        c->CopyResource(r, x); D3D11_MAPPED_SUBRESOURCE m; if (FAILED(c->Map(r, 0, D3D11_MAP_READ, 0, &m))) { fail++; continue; }
        BYTE *p = (BYTE *)m.pData + 200 * m.RowPitch + 800; if (p[2] != 1 || p[1] != (BYTE)i || p[0] != 2) { if (!bad2++) printf("round %d: Direct3D sees %02x%02x%02x\n", i, p[2], p[1], p[0]); }
        c->Unmap(r, 0);
    }
    printf("GDI reads %d wrong, Direct3D reads %d wrong, %d failed\n", bad, bad2, fail); return bad || bad2 || fail;
}
