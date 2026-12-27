// Direct3D 12: the same 216 textured, lit, turning cubes as d3dwin.cpp, in a window or full screen, checked by reading the picture back.
// usage: d3d12win <name> [seconds] [vsync 0/1] [width height]      W_DRAWS times the scene, W_CPU ms of program work per picture
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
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
static ID3D12Device *d; static ID3D12CommandQueue *q; static ID3D12GraphicsCommandList *cl; static ID3D12Fence *fe; static HANDLE ev; static UINT64 fv;
static ID3D12Resource *buf(D3D12_HEAP_TYPE t, UINT64 n, const void *p = 0)
{
    D3D12_HEAP_PROPERTIES hp = {}; hp.Type = t; D3D12_RESOURCE_DESC r = {}; r.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; r.Width = n; r.Height = r.DepthOrArraySize = r.MipLevels = 1; r.SampleDesc.Count = 1; r.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource *o = 0; if (FAILED(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &r, t == D3D12_HEAP_TYPE_READBACK ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_GENERIC_READ, 0, IID_PPV_ARGS(&o)))) { puts("no buffer"); return 0; }
    if (p) { void *m; o->Map(0, 0, &m); memcpy(m, p, n); o->Unmap(0, 0); } return o;
}
static void wait(UINT64 v) { if (fe->GetCompletedValue() < v) { fe->SetEventOnCompletion(v, ev); WaitForSingleObject(ev, 10000); } }
static void go() { cl->Close(); ID3D12CommandList *l = cl; q->ExecuteCommandLists(1, &l); q->Signal(fe, ++fv); }
static void bar(ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) { D3D12_RESOURCE_BARRIER x = {}; x.Transition.pResource = r; x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; x.Transition.StateBefore = a; x.Transition.StateAfter = b; cl->ResourceBarrier(1, &x); }
static void where(DWORD64 a, char *o) { HMODULE m = 0; char n[260] = "?"; if (GetModuleHandleExA(6, (LPCSTR)a, &m)) GetModuleFileNameA(m, n, 260); sprintf(o, "%s+%llx", n, a - (DWORD64)m); }
static LONG CALLBACK crash(EXCEPTION_POINTERS *e)      // says where a program fault is
{
    static int n; if (e->ExceptionRecord->ExceptionCode != 0xC0000005 || n++) return EXCEPTION_CONTINUE_SEARCH;
    char o[400]; where((DWORD64)e->ExceptionRecord->ExceptionAddress, o); printf("CRASH at %s, address %llx\n", o, (DWORD64)e->ExceptionRecord->ExceptionInformation[1]);
#if defined(__aarch64__)
    where(e->ContextRecord->Lr, o); printf("  from %s\n", o); DWORD64 *f = (DWORD64 *)e->ContextRecord->Fp; for (int i = 0; i < 14 && f && f[1]; i++) { where(f[1], o); printf("  from %s\n", o); if (f[0] <= (DWORD64)f) break; f = (DWORD64 *)f[0]; }
#else
    void *b[30]; int k = CaptureStackBackTrace(0, 30, b, 0); for (int i = 0; i < k; i++) { where((DWORD64)(ULONG_PTR)b[i], o); printf("  from %s\n", o); }
#endif
    fflush(stdout); return EXCEPTION_CONTINUE_SEARCH;
}
int main(int argc, char **argv)
{
    AddVectoredExceptionHandler(1, crash);
    double cpu = env("W_CPU", 0); int draws = (int)env("W_DRAWS", 1);
    const char *name = argc > 1 ? argv[1] : "d3d12"; double secs = argc > 2 ? atof(argv[2]) : 8; int vs = argc > 3 ? atoi(argv[3]) : 0;
    SetProcessDPIAware(); int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), W = argc > 5 ? atoi(argv[4]) : sw * 3 / 5, H = argc > 5 ? atoi(argv[5]) : sh * 3 / 5;
    WNDCLASSA wc = {}; wc.lpfnWndProc = wp; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "nxd3d12"; wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW); RegisterClassA(&wc);
    RECT rc = { 0, 0, W, H }; DWORD style = argc > 5 && W >= sw ? WS_POPUP : WS_OVERLAPPEDWINDOW; AdjustWindowRect(&rc, style, 0);
    HWND hw = CreateWindowExA(WS_EX_TOPMOST, "nxd3d12", "Direct3D 12 on the Adreno 830", style | WS_VISIBLE, style == WS_POPUP ? 0 : sw / 8, style == WS_POPUP ? 0 : sh / 8, rc.right - rc.left, rc.bottom - rc.top, 0, 0, wc.hInstance, 0);
    IDXGIFactory5 *fa; Q(CreateDXGIFactory2(0, IID_PPV_ARGS(&fa))); BOOL tear = 0; fa->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof(tear));
    IDXGIAdapter1 *ad; Q(fa->EnumAdapters1(0, &ad)); DXGI_ADAPTER_DESC1 de; ad->GetDesc1(&de); printf("adapter \"%ls\" vendor %04x memory %llu MB tearing %d\n", de.Description, de.VendorId, (unsigned long long)de.DedicatedVideoMemory >> 20, tear); fflush(stdout);
    Q(D3D12CreateDevice(ad, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d)));
    D3D_FEATURE_LEVEL fl[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_2 }; D3D12_FEATURE_DATA_FEATURE_LEVELS f = { 5, fl }; d->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &f, sizeof(f));
    D3D12_FEATURE_DATA_SHADER_MODEL sm = { (D3D_SHADER_MODEL)0x67 }; while (FAILED(d->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm))) && sm.HighestShaderModel > 0x51) sm.HighestShaderModel = (D3D_SHADER_MODEL)(sm.HighestShaderModel - 1);
    D3D12_FEATURE_DATA_D3D12_OPTIONS op = {}; d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &op, sizeof(op)); printf("feature level %x shader model %x binding tier %d tiled %d heap tier %d\n", f.MaxSupportedFeatureLevel, sm.HighestShaderModel, op.ResourceBindingTier, op.TiledResourcesTier, op.ResourceHeapTier); fflush(stdout);
    D3D12_COMMAND_QUEUE_DESC qd = {}; Q(d->CreateCommandQueue(&qd, IID_PPV_ARGS(&q))); Q(d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fe))); ev = CreateEventA(0, 0, 0, 0);
    enum { B = 3 }; DXGI_SWAP_CHAIN_DESC1 sd = {}; sd.Width = W; sd.Height = H; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = B; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Flags = tear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    IDXGISwapChain1 *s1; Q(fa->CreateSwapChainForHwnd(q, hw, &sd, 0, 0, &s1)); IDXGISwapChain3 *sc; Q(s1->QueryInterface(IID_PPV_ARGS(&sc)));
    ID3DBlob *bv, *bp, *er = 0, *rb; HRESULT h = D3DCompile(hlsl, sizeof(hlsl) - 1, 0, 0, 0, "vs", "vs_5_1", 0, 0, &bv, &er); if (FAILED(h)) { printf("vs: %s\n", er ? (char *)er->GetBufferPointer() : ""); return 1; }
    h = D3DCompile(hlsl, sizeof(hlsl) - 1, 0, 0, 0, "ps", "ps_5_1", 0, 0, &bp, &er); if (FAILED(h)) { printf("ps: %s\n", er ? (char *)er->GetBufferPointer() : ""); return 1; }
    D3D12_DESCRIPTOR_RANGE dr = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 }; D3D12_ROOT_PARAMETER rp[2] = {}; rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 4; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 1; rp[1].DescriptorTable.pDescriptorRanges = &dr;
    D3D12_STATIC_SAMPLER_DESC ss = {}; ss.Filter = D3D12_FILTER_ANISOTROPIC; ss.MaxAnisotropy = 8; ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP; ss.MaxLOD = 99; ss.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    D3D12_ROOT_SIGNATURE_DESC rs = { 2, rp, 1, &ss, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT }; Q(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rb, &er)); ID3D12RootSignature *R; Q(d->CreateRootSignature(0, rb->GetBufferPointer(), rb->GetBufferSize(), IID_PPV_ARGS(&R)));
    D3D12_INPUT_ELEMENT_DESC il[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 } };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = R; pd.VS = { bv->GetBufferPointer(), bv->GetBufferSize() }; pd.PS = { bp->GetBufferPointer(), bp->GetBufferSize() }; pd.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; pd.SampleMask = ~0u; pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; pd.RasterizerState.DepthClipEnable = 1;
    pd.DepthStencilState.DepthEnable = 1; pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL; pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS; pd.InputLayout = { il, 3 }; pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets = 1; pd.RTVFormats[0] = sd.Format; pd.DSVFormat = DXGI_FORMAT_D32_FLOAT; pd.SampleDesc.Count = 1;
    ID3D12PipelineState *P; double tp0 = ms(); Q(d->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&P))); printf("pipeline %.1f ms\n", ms() - tp0);
    float vb[24][8]; uint16_t ib[36]; for (int f = 0; f < 6; f++) { int a = f / 2, s = f & 1 ? -1 : 1; for (int k = 0; k < 4; k++) { float *q = vb[f * 4 + k]; float x = k & 1 ? 1.f : -1.f, y = k & 2 ? 1.f : -1.f;
        q[a] = (float)s; q[(a + 1) % 3] = x * s; q[(a + 2) % 3] = y; q[3] = q[4] = q[5] = 0; q[3 + a] = (float)s; q[6] = x * .5f + .5f; q[7] = y * .5f + .5f; } int o[6] = { 0, 1, 2, 2, 1, 3 }; for (int k = 0; k < 6; k++) ib[f * 6 + k] = (uint16_t)(f * 4 + o[k]); }
    ID3D12Resource *Bv = buf(D3D12_HEAP_TYPE_UPLOAD, sizeof(vb), vb), *Bi = buf(D3D12_HEAP_TYPE_UPLOAD, sizeof(ib), ib); D3D12_VERTEX_BUFFER_VIEW vv = { Bv->GetGPUVirtualAddress(), sizeof(vb), 32 }; D3D12_INDEX_BUFFER_VIEW iv = { Bi->GetGPUVirtualAddress(), sizeof(ib), DXGI_FORMAT_R16_UINT };
    static uint32_t tx[256 * 256]; for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) { bool edge = x < 10 || y < 10 || x > 245 || y > 245, chk = ((x >> 5) ^ (y >> 5)) & 1; tx[y * 256 + x] = edge ? 0xFF30C0FF : chk ? 0xFFFFFFFF : 0xFF909090; }
    ID3D12CommandAllocator *al[B]; for (int i = 0; i < B; i++) Q(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&al[i]))); Q(d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al[0], 0, IID_PPV_ARGS(&cl)));
    D3D12_DESCRIPTOR_HEAP_DESC hd = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, B, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 }; ID3D12DescriptorHeap *hr, *hz, *hs; Q(d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&hr))); hd.NumDescriptors = 1; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV; Q(d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&hz)));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; Q(d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&hs))); UINT inc = d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC rd = {}; rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = rd.Height = 256; rd.DepthOrArraySize = 1; rd.MipLevels = 4; rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rd.SampleDesc.Count = 1;
    ID3D12Resource *T, *Z; Q(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, 0, IID_PPV_ARGS(&T))); D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[4]; UINT64 tot; d->GetCopyableFootprints(&rd, 0, 4, 0, fp, 0, 0, &tot); ID3D12Resource *U = buf(D3D12_HEAP_TYPE_UPLOAD, tot); uint8_t *um; Q(U->Map(0, 0, (void **)&um));
    for (int m = 0, n = 256; m < 4; m++, n /= 2) { if (m) for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) { uint32_t a[4] = { tx[2 * y * 2 * n + 2 * x], tx[2 * y * 2 * n + 2 * x + 1], tx[(2 * y + 1) * 2 * n + 2 * x], tx[(2 * y + 1) * 2 * n + 2 * x + 1] }, o = 0; for (int k = 0; k < 32; k += 8) o |= (((a[0] >> k & 255) + (a[1] >> k & 255) + (a[2] >> k & 255) + (a[3] >> k & 255)) / 4) << k; tx[y * n + x] = o; }
        for (int y = 0; y < n; y++) memcpy(um + fp[m].Offset + y * fp[m].Footprint.RowPitch, tx + y * n, n * 4); D3D12_TEXTURE_COPY_LOCATION a = { T, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, b = { U, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }; a.SubresourceIndex = m; b.PlacedFootprint = fp[m]; cl->CopyTextureRegion(&a, 0, 0, 0, &b, 0); }
    bar(T, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); d->CreateShaderResourceView(T, 0, hs->GetCPUDescriptorHandleForHeapStart());
    rd.Width = W; rd.Height = H; rd.MipLevels = 1; rd.Format = DXGI_FORMAT_D32_FLOAT; rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL; D3D12_CLEAR_VALUE cv = {}; cv.Format = rd.Format; cv.DepthStencil.Depth = 1; Q(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv, IID_PPV_ARGS(&Z))); d->CreateDepthStencilView(Z, 0, hz->GetCPUDescriptorHandleForHeapStart());
    ID3D12Resource *bb[B]; for (int i = 0; i < B; i++) { Q(sc->GetBuffer(i, IID_PPV_ARGS(&bb[i]))); D3D12_CPU_DESCRIPTOR_HANDLE c = hr->GetCPUDescriptorHandleForHeapStart(); c.ptr += i * inc; d->CreateRenderTargetView(bb[i], 0, c); }
    ID3D12QueryHeap *qh; D3D12_QUERY_HEAP_DESC qh0 = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2, 0 }; Q(d->CreateQueryHeap(&qh0, IID_PPV_ARGS(&qh))); ID3D12Resource *qr = buf(D3D12_HEAP_TYPE_READBACK, 16); cl->EndQuery(qh, D3D12_QUERY_TYPE_TIMESTAMP, 0); cl->ResolveQueryData(qh, D3D12_QUERY_TYPE_TIMESTAMP, 0, 1, qr, 0);
    LARGE_INTEGER qa, qb, qf; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&qa); go(); wait(fv); QueryPerformanceCounter(&qb); UINT64 *qm, gf = 0, g = 0, cc0 = 0; q->GetTimestampFrequency(&gf); qr->Map(0, 0, (void **)&qm); h = q->GetClockCalibration(&g, &cc0);
    printf("clock: GPU %.6f s, program %.6f to %.6f s; calibration %08lx says GPU %.6f at %.6f; %llu Hz %llu Hz\n", (double)qm[0] / gf, (double)qa.QuadPart / qf.QuadPart, (double)qb.QuadPart / qf.QuadPart, h, (double)g / gf, (double)cc0 / qf.QuadPart, (unsigned long long)gf, (unsigned long long)qf.QuadPart);
    UINT64 done[B] = {}; UINT pitch = (W * 4 + 255) & ~255; ID3D12Resource *rbk = buf(D3D12_HEAP_TYPE_READBACK, (UINT64)pitch * H);
    puts("set up"); fflush(stdout); double t0 = ms(), tm = t0, worst = 0, last = t0; int fr = 0, shot = 0;
    while (!quit && ms() - t0 < secs * 1000) {
        MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
        UINT i = sc->GetCurrentBackBufferIndex(); wait(done[i]); double now = (ms() - t0) / 1000; Q(al[i]->Reset()); Q(cl->Reset(al[i], P));
        float cc[4] = { (float)now, (float)W / H, 216, 1 }, bg[4] = { 0.06f, 0.09f, 0.18f, 1 }; D3D12_CPU_DESCRIPTOR_HANDLE rt = hr->GetCPUDescriptorHandleForHeapStart(), zv = hz->GetCPUDescriptorHandleForHeapStart(); rt.ptr += i * inc;
        bar(bb[i], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET); cl->OMSetRenderTargets(1, &rt, 0, &zv); cl->ClearRenderTargetView(rt, bg, 0, 0); cl->ClearDepthStencilView(zv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, 0);
        D3D12_VIEWPORT vp = { 0, 0, (float)W, (float)H, 0, 1 }; D3D12_RECT sr = { 0, 0, W, H }; cl->RSSetViewports(1, &vp); cl->RSSetScissorRects(1, &sr); cl->SetGraphicsRootSignature(R); cl->SetDescriptorHeaps(1, &hs); cl->SetGraphicsRoot32BitConstants(0, 4, cc, 0); cl->SetGraphicsRootDescriptorTable(1, hs->GetGPUDescriptorHandleForHeapStart());
        cl->IASetVertexBuffers(0, 1, &vv); cl->IASetIndexBuffer(&iv); cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); for (int k = 0; k < draws; k++) cl->DrawIndexedInstanced(36, 216, 0, 0, 0);
        bool take = !shot && now > secs * 0.4;
        if (take) { bar(bb[i], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE); D3D12_TEXTURE_COPY_LOCATION a = { rbk, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, b = { bb[i], D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }; a.PlacedFootprint.Footprint = { sd.Format, (UINT)W, (UINT)H, 1, pitch }; cl->CopyTextureRegion(&a, 0, 0, 0, &b, 0); bar(bb[i], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT); }
        else bar(bb[i], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        if (cpu > 0) { double e = ms() + cpu; while (ms() < e) ; }
        go(); done[i] = fv;
        if (take) {
            shot = 1; wait(fv); uint8_t *s0; Q(rbk->Map(0, 0, (void **)&s0)); int cov = 0; char fn[200]; snprintf(fn, 200, "C:\\peach-stage1\\turnip\\%s.ppm", name); FILE *o = fopen(fn, "wb"); if (o) fprintf(o, "P6 %d %d 255\n", W, H); uint8_t *l = (uint8_t *)malloc(W * 3);
            for (int y = 0; y < H; y++) { uint8_t *s = s0 + (size_t)y * pitch; for (int x = 0; x < W; x++) { l[3 * x] = s[4 * x]; l[3 * x + 1] = s[4 * x + 1]; l[3 * x + 2] = s[4 * x + 2]; cov += s[4 * x] != s0[0] || s[4 * x + 1] != s0[1]; } if (o) fwrite(l, 1, W * 3, o); }
            if (o) fclose(o); free(l); printf("read back: corner %d %d %d (want 15 23 46), %.1f %% covered\n", s0[0], s0[1], s0[2], 100.0 * cov / W / H); fflush(stdout); last = tm = ms(); fr = 0; worst = 0;
        }
        h = sc->Present(vs, !vs && tear ? DXGI_PRESENT_ALLOW_TEARING : 0); if (FAILED(h)) { printf("Present %08lx, reason %08lx\n", h, d->GetDeviceRemovedReason()); return 1; } fr++; double x = ms(); if (x - last > worst) worst = x - last; last = x;
    }
    printf("%s: %dx%d %.1f frames/s, longest frame %.1f ms\n", name, W, H, fr * 1000 / (ms() - tm), worst); wait(fv); puts("END ok"); return 0;
}
