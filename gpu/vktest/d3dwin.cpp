// Direct3D 11: 216 textured, lit, turning cubes with depth, mip maps and blending in a window. The picture is read back and checked too.
// usage: d3dwin <name> [seconds] [vsync 0/1] [width height]
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static bool quit;
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM a, LPARAM b) { if (m == WM_CLOSE || m == WM_DESTROY) { quit = true; return 0; } return DefWindowProcA(h, m, a, b); }
#define Q(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("%s = %08lx\n", #x, h_); fflush(stdout); return 1; } } while (0)
static double ms() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
static const char hlsl[] = R"(
cbuffer C : register(b0) { float t, aspect, n, alpha; };
Texture2D tex : register(t0); SamplerState smp : register(s0);
struct V { float3 p : POSITION; float3 n : NORMAL; float2 uv : TEXCOORD; };
struct I { float4 p : SV_Position; float3 n : NORMAL; float2 uv : TEXCOORD0; float3 c : COLOR; };
float3x3 rot(float a, float b) { float c = cos(a), s = sin(a), d = cos(b), e = sin(b); return mul(float3x3(c,0,s, 0,1,0, -s,0,c), float3x3(1,0,0, 0,d,-e, 0,e,d)); }
I vs(V v, uint i : SV_InstanceID) {
  I o; float3 at = (float3(i % 6, (i / 6) % 6, i / 36) - 2.5) * 1.4;
  float3x3 r = rot(t + i * 0.37, t * 0.7 + i * 0.21), w = rot(t * 0.3 + 0.6, 0.45);
  float3 p = mul(w, at + mul(r, v.p * 0.45)); p.z += 12;
  o.n = mul(w, mul(r, v.n)); o.uv = v.uv; o.c = 0.4 + 0.6 * float3(i % 6, (i / 6) % 6, i / 36) / 5;
  o.p = float4(p.x * 2 / aspect, p.y * 2, (p.z - 1) * 30.0 / 29.0, p.z); return o; }
float4 ps(I i) : SV_Target { float l = saturate(dot(normalize(i.n), normalize(float3(-0.5, 0.7, -0.6)))); return float4(tex.Sample(smp, i.uv).rgb * i.c * (0.25 + 0.75 * l), alpha); }
)";
static double env(const char *n, double d) { char b[32]; return GetEnvironmentVariableA(n, b, 32) ? atof(b) : d; }
int main(int argc, char **argv)
{
    // environment: W_CPU ms of program work per picture, W_DRAWS times the scene, W_SWAP 1 = old copying swap chain, W_FS 1 = real full screen
    double cpu = env("W_CPU", 0); int draws = (int)env("W_DRAWS", 1), oldswap = (int)env("W_SWAP", 0), full = (int)env("W_FS", 0);
    const char *name = argc > 1 ? argv[1] : "d3d"; double secs = argc > 2 ? atof(argv[2]) : 8; int vs = argc > 3 ? atoi(argv[3]) : 0;
    SetProcessDPIAware(); int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), W = argc > 5 ? atoi(argv[4]) : sw * 3 / 5, H = argc > 5 ? atoi(argv[5]) : sh * 3 / 5;
    WNDCLASSA wc = {}; wc.lpfnWndProc = wp; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "nxd3d"; wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW); RegisterClassA(&wc);
    RECT rc = { 0, 0, W, H }; DWORD style = argc > 5 && W >= sw ? WS_POPUP : WS_OVERLAPPEDWINDOW; AdjustWindowRect(&rc, style, 0);
    HWND hw = CreateWindowExA(WS_EX_TOPMOST, "nxd3d", "Direct3D 11 on the Adreno 830", style | WS_VISIBLE, style == WS_POPUP ? 0 : sw / 8, style == WS_POPUP ? 0 : sh / 8, rc.right - rc.left, rc.bottom - rc.top, 0, 0, wc.hInstance, 0);
    IDXGIFactory1 *fa; Q(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&fa));
    IDXGIAdapter1 *ad; Q(fa->EnumAdapters1(0, &ad)); DXGI_ADAPTER_DESC1 de; ad->GetDesc1(&de); printf("adapter \"%ls\" vendor %04x memory %llu MB\n", de.Description, de.VendorId, (unsigned long long)de.DedicatedVideoMemory >> 20);
    ID3D11Device *d; ID3D11DeviceContext *c; D3D_FEATURE_LEVEL want[] = { D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 }, got;
    Q(D3D11CreateDevice(ad, D3D_DRIVER_TYPE_UNKNOWN, 0, 0, want, 5, D3D11_SDK_VERSION, &d, &got, &c)); printf("feature level %x\n", got); fflush(stdout);
    DXGI_SWAP_CHAIN_DESC sd = {}; sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = (UINT)env("W_BUFS", 2); sd.OutputWindow = hw; sd.Windowed = 1; sd.SwapEffect = oldswap ? DXGI_SWAP_EFFECT_DISCARD : DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Flags = full ? DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH : 0; IDXGISwapChain *sc; Q(fa->CreateSwapChain(d, &sd, &sc));
    if (full) { Sleep(600); IDXGIOutput *ou; UINT nm = 0; ad->EnumOutputs(0, &ou); ou->GetDisplayModeList(sd.BufferDesc.Format, 0, &nm, 0); static DXGI_MODE_DESC md[256]; if (nm > 256) nm = 256; ou->GetDisplayModeList(sd.BufferDesc.Format, 0, &nm, md);
        for (UINT i = 0; i < nm; i++) printf("mode = %ux%u %u/%u\n", md[i].Width, md[i].Height, md[i].RefreshRate.Numerator, md[i].RefreshRate.Denominator);
        HRESULT f = sc->SetFullscreenState(TRUE, 0); printf("foreground %d\n", GetForegroundWindow() == hw); printf("full screen = %08lx\n", f); f = sc->ResizeBuffers(0, W, H, DXGI_FORMAT_UNKNOWN, sd.Flags); printf("resize = %08lx\n", f); fflush(stdout); }
    ID3DBlob *bv, *bp, *er = 0; HRESULT h = D3DCompile(hlsl, sizeof(hlsl) - 1, 0, 0, 0, "vs", "vs_5_0", 0, 0, &bv, &er); if (FAILED(h)) { printf("vs: %s\n", er ? (char *)er->GetBufferPointer() : ""); return 1; }
    h = D3DCompile(hlsl, sizeof(hlsl) - 1, 0, 0, 0, "ps", "ps_5_0", 0, 0, &bp, &er); if (FAILED(h)) { printf("ps: %s\n", er ? (char *)er->GetBufferPointer() : ""); return 1; }
    ID3D11VertexShader *v; ID3D11PixelShader *p; Q(d->CreateVertexShader(bv->GetBufferPointer(), bv->GetBufferSize(), 0, &v)); Q(d->CreatePixelShader(bp->GetBufferPointer(), bp->GetBufferSize(), 0, &p));
    D3D11_INPUT_ELEMENT_DESC il[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    ID3D11InputLayout *lay; Q(d->CreateInputLayout(il, 3, bv->GetBufferPointer(), bv->GetBufferSize(), &lay));
    float vb[24][8]; uint16_t ib[36]; for (int f = 0; f < 6; f++) { int a = f / 2, s = f & 1 ? -1 : 1; for (int k = 0; k < 4; k++) { float *q = vb[f * 4 + k]; float x = k & 1 ? 1.f : -1.f, y = k & 2 ? 1.f : -1.f;
        q[a] = (float)s; q[(a + 1) % 3] = x * s; q[(a + 2) % 3] = y; q[3] = q[4] = q[5] = 0; q[3 + a] = (float)s; q[6] = x * .5f + .5f; q[7] = y * .5f + .5f; } int o[6] = { 0, 1, 2, 2, 1, 3 }; for (int k = 0; k < 6; k++) ib[f * 6 + k] = (uint16_t)(f * 4 + o[k]); }
    D3D11_BUFFER_DESC b = { sizeof(vb), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER }; D3D11_SUBRESOURCE_DATA sr = { vb }; ID3D11Buffer *B, *IB, *CB; Q(d->CreateBuffer(&b, &sr, &B));
    b.ByteWidth = sizeof(ib); b.BindFlags = D3D11_BIND_INDEX_BUFFER; sr.pSysMem = ib; Q(d->CreateBuffer(&b, &sr, &IB)); b.ByteWidth = 16; b.Usage = D3D11_USAGE_DYNAMIC; b.BindFlags = D3D11_BIND_CONSTANT_BUFFER; b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; Q(d->CreateBuffer(&b, 0, &CB));
    static uint32_t tx[256 * 256]; for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) { bool edge = x < 10 || y < 10 || x > 245 || y > 245, chk = ((x >> 5) ^ (y >> 5)) & 1; tx[y * 256 + x] = edge ? 0xFF30C0FF : chk ? 0xFFFFFFFF : 0xFF909090; }
    D3D11_TEXTURE2D_DESC td = { 256, 256, 0, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS };
    ID3D11Texture2D *T; Q(d->CreateTexture2D(&td, 0, &T)); c->UpdateSubresource(T, 0, 0, tx, 1024, 0); ID3D11ShaderResourceView *srv; Q(d->CreateShaderResourceView(T, 0, &srv)); c->GenerateMips(srv);
    D3D11_SAMPLER_DESC smd = {}; smd.Filter = D3D11_FILTER_ANISOTROPIC; smd.MaxAnisotropy = 8; smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; smd.MaxLOD = 99; smd.ComparisonFunc = D3D11_COMPARISON_NEVER; ID3D11SamplerState *S; Q(d->CreateSamplerState(&smd, &S));
    ID3D11Texture2D *bb, *Z, *st; Q(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb)); ID3D11RenderTargetView *rt; Q(d->CreateRenderTargetView(bb, 0, &rt));
    D3D11_TEXTURE2D_DESC zd = { (UINT)W, (UINT)H, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL }; Q(d->CreateTexture2D(&zd, 0, &Z)); ID3D11DepthStencilView *zv; Q(d->CreateDepthStencilView(Z, 0, &zv));
    D3D11_TEXTURE2D_DESC xd; bb->GetDesc(&xd); xd.Usage = D3D11_USAGE_STAGING; xd.BindFlags = 0; xd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; xd.MiscFlags = 0; Q(d->CreateTexture2D(&xd, 0, &st));
    D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = 1; ID3D11RasterizerState *R; Q(d->CreateRasterizerState(&rd, &R));
    puts("set up"); fflush(stdout); double t0 = ms(), tm = t0, worst = 0, last = t0; int fr = 0, shot = 0;
    while (!quit && ms() - t0 < secs * 1000) {
        MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
        double now = (ms() - t0) / 1000; D3D11_MAPPED_SUBRESOURCE mp; Q(c->Map(CB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp)); float cc[4] = { (float)now, (float)W / H, 216, 1 }; memcpy(mp.pData, cc, 16); c->Unmap(CB, 0);
        float bg[4] = { 0.06f, 0.09f, 0.18f, 1 }; c->ClearRenderTargetView(rt, bg); c->ClearDepthStencilView(zv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0); c->OMSetRenderTargets(1, &rt, zv);
        D3D11_VIEWPORT vp = { 0, 0, (float)W, (float)H, 0, 1 }; c->RSSetViewports(1, &vp); c->RSSetState(R); UINT sd_ = 32, of = 0; c->IASetVertexBuffers(0, 1, &B, &sd_, &of); c->IASetIndexBuffer(IB, DXGI_FORMAT_R16_UINT, 0); c->IASetInputLayout(lay);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); c->VSSetShader(v, 0, 0); c->PSSetShader(p, 0, 0); c->VSSetConstantBuffers(0, 1, &CB); c->PSSetConstantBuffers(0, 1, &CB); c->PSSetShaderResources(0, 1, &srv); c->PSSetSamplers(0, 1, &S);
        for (int k = 0; k < draws; k++) c->DrawIndexedInstanced(36, 216, 0, 0, 0);
        if (cpu > 0) { double e = ms() + cpu; while (ms() < e) ; }
        if (!shot && now > secs * 0.4) {
            shot = 1; c->CopyResource(st, bb); Q(c->Map(st, 0, D3D11_MAP_READ, 0, &mp)); int cov = 0; uint8_t *q = (uint8_t *)mp.pData; int bgb = q[0], bgg = q[1], bgr = q[2];
            char fn[200]; snprintf(fn, 200, "C:\\peach-stage1\\turnip\\%s.ppm", name); FILE *o = fopen(fn, "wb"); fprintf(o, "P6 %d %d 255\n", W, H); uint8_t *l = (uint8_t *)malloc(W * 3);
            for (int y = 0; y < H; y++) { uint8_t *s = q + y * mp.RowPitch; for (int x = 0; x < W; x++) { l[3 * x] = s[4 * x + 2]; l[3 * x + 1] = s[4 * x + 1]; l[3 * x + 2] = s[4 * x]; cov += s[4 * x] != bgb || s[4 * x + 1] != bgg; } fwrite(l, 1, W * 3, o); }
            fclose(o); free(l); c->Unmap(st, 0); printf("read back: corner %d %d %d (want 15 23 46), %.1f %% covered\n", bgr, bgg, bgb, 100.0 * cov / W / H); fflush(stdout); last = tm = ms(); fr = 0; worst = 0;
        }
        static double tp, tl; static int np; double a0 = ms();
        h = sc->Present(vs, 0); tp += ms() - a0; tl += a0 - now * 1000 - t0; np++;
        if (np == 200) { printf("average = %.2f ms before present, %.2f ms in present\n", tl / np, tp / np); fflush(stdout); }
        if (FAILED(h)) { printf("Present %08lx, reason %08lx\n", h, d->GetDeviceRemovedReason()); return 1; } fr++; double x = ms(); if (x - last > worst) worst = x - last; last = x;
    }
    printf("%s: %dx%d %.1f frames/s, longest frame %.1f ms\n", name, W, H, fr * 1000 / (ms() - tm), worst); if (full) sc->SetFullscreenState(FALSE, 0); c->ClearState(); c->Flush(); puts("END ok"); return 0;
}
