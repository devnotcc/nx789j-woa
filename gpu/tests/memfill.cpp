// Fills graphics memory with 5.5 MB textures until it is refused.  usage: memfill [max MB] [hold s]
// Right: the refusal is E_OUTOFMEMORY, the device stays, and after giving some back creation works again.
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
int main(int c, char **v)
{
    unsigned most = c > 1 ? atoi(v[1]) : 8000, hold = c > 2 ? atoi(v[2]) : 0;
    ID3D11Device *d; ID3D11DeviceContext *x; D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &d, &fl, &x);
    printf("device %08lx level %x\n", hr, fl); if (FAILED(hr)) return 1;
    D3D11_TEXTURE2D_DESC t = {}; t.Width = 1344; t.Height = 1024; t.MipLevels = t.ArraySize = 1; t.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    t.SampleDesc.Count = 1; t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    std::vector<ID3D11Texture2D *> a; DWORD t0 = GetTickCount(); hr = S_OK;
    while (a.size() * 5.376 < most) { ID3D11Texture2D *p = NULL; hr = d->CreateTexture2D(&t, NULL, &p); if (FAILED(hr)) break; a.push_back(p); }
    printf("%u MB in %lu ms, then %08lx, device %08lx\n", (unsigned)(a.size() * 5.376), GetTickCount() - t0, hr, d->GetDeviceRemovedReason()); fflush(stdout);
    if (hold) Sleep(hold * 1000);
    for (int i = 0; i < 40 && a.size(); i++) { a.back()->Release(); a.pop_back(); }
    x->ClearState(); x->Flush(); Sleep(1500);
    ID3D11Texture2D *p = NULL; HRESULT h2 = d->CreateTexture2D(&t, NULL, &p); ID3D11RenderTargetView *r = NULL; unsigned px = 0;
    if (p && SUCCEEDED(d->CreateRenderTargetView(p, NULL, &r))) {
        float col[4] = { 1, 0, 1, 1 }; x->ClearRenderTargetView(r, col);
        t.Usage = D3D11_USAGE_STAGING; t.BindFlags = 0; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ; ID3D11Texture2D *s = NULL; D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(d->CreateTexture2D(&t, NULL, &s))) { x->CopyResource(s, p); if (SUCCEEDED(x->Map(s, 0, D3D11_MAP_READ, 0, &m))) px = *(unsigned *)m.pData; }
    }
    printf("after giving 215 MB back: create %08lx, drawn pixel %08x (right: ffff00ff), device %08lx\n", h2, px, d->GetDeviceRemovedReason());
    return px == 0xffff00ff ? 0 : 2;
}
