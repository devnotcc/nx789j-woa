// Checks our Direct3D driver through Windows' own d3d11.dll.   nxtest [rounds]      (child: nxtest open <handle> <colour>)
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define Q(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("FAILED line %d: %s = %08lx\n", __LINE__, #x, (unsigned long)h_); fflush(stdout); ExitProcess(1); } } while (0)
static ID3D11Device *d; static ID3D11DeviceContext *c; static ID3D11Device1 *d1;
static int bad;
static void say(const char *w, bool ok) { printf("%-58s %s\n", w, ok ? "ok" : "WRONG"); fflush(stdout); if (!ok) bad++; }
static bool start(void)
{
    IDXGIFactory1 *f; Q(CreateDXGIFactory1(IID_PPV_ARGS(&f)));
    IDXGIAdapter1 *a, *pick = 0;
    for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 e; a->GetDesc1(&e);
        IDXGIOutput *o = 0; bool out = a->EnumOutputs(0, &o) == S_OK;
        if (__argc < 3) printf("adapter %u: %ls  flags %x  dedicated %llu MB  shared %llu MB  screen %s\n", i, e.Description, e.Flags, (unsigned long long)e.DedicatedVideoMemory >> 20,
               (unsigned long long)e.SharedSystemMemory >> 20, out ? "yes" : "no");
        if (wcsstr(e.Description, L"Adreno")) pick = a;
    }
    fflush(stdout);
    if (!pick) { puts("no Adreno adapter"); return false; }
    D3D_FEATURE_LEVEL want[] = { D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 }, got;
    Q(D3D11CreateDevice(pick, D3D_DRIVER_TYPE_UNKNOWN, 0, D3D11_CREATE_DEVICE_BGRA_SUPPORT, want, 5, D3D11_SDK_VERSION, &d, &got, &c));
    Q(d->QueryInterface(&d1));
    if (__argc < 3) printf("feature level %x\n", got); fflush(stdout);
    return true;
}
static unsigned long long count(ID3D11Texture2D *t, unsigned want, unsigned *first)
{
    D3D11_TEXTURE2D_DESC e; t->GetDesc(&e); e.Usage = D3D11_USAGE_STAGING; e.BindFlags = 0; e.MiscFlags = 0; e.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *s; Q(d->CreateTexture2D(&e, 0, &s)); c->CopyResource(s, t);
    D3D11_MAPPED_SUBRESOURCE m; Q(c->Map(s, 0, D3D11_MAP_READ, 0, &m));
    unsigned long long n = 0; *first = *(unsigned *)m.pData;
    for (UINT y = 0; y < e.Height; y++) for (UINT x = 0; x < e.Width; x++) n += ((unsigned *)((char *)m.pData + y * m.RowPitch))[x] == want;
    c->Unmap(s, 0); s->Release(); return n;
}
static ID3D11Texture2D *tex(UINT w, UINT h, UINT misc, UINT bind)
{
    D3D11_TEXTURE2D_DESC e = { w, h, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, bind, 0, misc };
    ID3D11Texture2D *t; Q(d->CreateTexture2D(&e, 0, &t)); return t;
}
static void clear(ID3D11Texture2D *t, unsigned bgra)
{
    ID3D11RenderTargetView *v; Q(d->CreateRenderTargetView(t, 0, &v));
    float f[4] = { ((bgra >> 16) & 255) / 255.f, ((bgra >> 8) & 255) / 255.f, (bgra & 255) / 255.f, (bgra >> 24) / 255.f };
    c->ClearRenderTargetView(v, f); v->Release();
}
static int child(HANDLE h, unsigned want, bool nt)
{
    ID3D11Texture2D *t;
    if (nt) Q(d1->OpenSharedResource1(h, IID_PPV_ARGS(&t))); else Q(d->OpenSharedResource(h, IID_PPV_ARGS(&t)));
    IDXGIKeyedMutex *k = 0; t->QueryInterface(&k);
    if (k) Q(k->AcquireSync(1, 5000));
    unsigned first; unsigned long long n = count(t, want, &first);
    clear(t, want ^ 0x00ffffff); c->Flush();
    if (k) { Q(k->ReleaseSync(2)); } else { unsigned f2; count(t, 0, &f2); }
    printf("   other program sees %llu of %u right, first %08x\n", n, 700 * 500, first); fflush(stdout);
    return n == 700 * 500 ? 0 : 3;
}
static void share(bool nt)
{
    unsigned col = nt ? 0xff3060c0 : 0xff10a040;
    ID3D11Texture2D *t = tex(700, 500, nt ? D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX : D3D11_RESOURCE_MISC_SHARED, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    HANDLE h = 0; IDXGIKeyedMutex *k = 0;
    if (nt) {
        IDXGIResource1 *r; Q(t->QueryInterface(&r)); SECURITY_ATTRIBUTES sa = { sizeof sa, 0, TRUE };
        Q(r->CreateSharedHandle(&sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, 0, &h)); Q(t->QueryInterface(&k)); Q(k->AcquireSync(0, 5000));
    } else { IDXGIResource *r; Q(t->QueryInterface(&r)); Q(r->GetSharedHandle(&h)); }
    clear(t, col); c->Flush();
    if (k) Q(k->ReleaseSync(1)); else { unsigned f; count(t, 0, &f); }
    char exe[MAX_PATH], cmd[600]; GetModuleFileNameA(0, exe, MAX_PATH); snprintf(cmd, sizeof cmd, "\"%s\" %s %llx %x", exe, nt ? "opennt" : "open", (unsigned long long)h, col);
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi; DWORD code = 99;
    if (!CreateProcessA(0, cmd, 0, 0, TRUE, 0, 0, 0, &si, &pi)) { say("start the second program", false); return; }
    WaitForSingleObject(pi.hProcess, 20000); GetExitCodeProcess(pi.hProcess, &code);
    say(nt ? "picture shared with another program (keyed mutex)" : "picture shared with another program (plain)", code == 0);
    if (k) Q(k->AcquireSync(2, 5000));
    unsigned first; unsigned long long n = count(t, col ^ 0x00ffffff, &first); say("   what the other program painted comes back", n == 700 * 500);
    if (n != 700 * 500) printf("   first %08x, %llu right\n", first, n);
    if (k) k->ReleaseSync(0); t->Release();
}
int main(int argc, char **argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (!start()) return 2;
    if (argc > 3) return child((HANDLE)(uintptr_t)strtoull(argv[2], 0, 16), strtoul(argv[3], 0, 16), !strcmp(argv[1], "opennt"));
    unsigned first; ID3D11Texture2D *t = tex(640, 480, 0, D3D11_BIND_RENDER_TARGET);
    clear(t, 0xff204080); say("clear and read back", count(t, 0xff204080, &first) == 640 * 480);
    HMODULE dc = LoadLibraryA("d3dcompiler_47.dll"); pD3DCompile comp = (pD3DCompile)(void *)GetProcAddress(dc, "D3DCompile");
    static const char hl[] = "cbuffer C:register(b0){float4 col;float4 off;};struct V{float4 p:SV_Position;float4 c:COLOR;};"
        "V vs(float2 p:POSITION,float4 c:COLOR){V v;v.p=float4(p+off.xy,0,1);v.c=c;return v;} float4 ps(V v):SV_Target{return v.c*col;}"
        "RWStructuredBuffer<uint> o:register(u0);StructuredBuffer<uint> i:register(t0);[numthreads(64,1,1)] void cs(uint3 d:SV_DispatchThreadID){o[d.x]=i[d.x]*3+d.x;}";
    ID3DBlob *b[3], *e = 0; const char *en[] = { "vs", "ps", "cs" }, *pr[] = { "vs_5_0", "ps_5_0", "cs_5_0" };
    for (int i = 0; i < 3; i++) if (FAILED(comp(hl, sizeof hl - 1, 0, 0, 0, en[i], pr[i], 0, 0, &b[i], &e))) { printf("%s\n", (char *)e->GetBufferPointer()); return 1; }
    ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11ComputeShader *cs;
    Q(d->CreateVertexShader(b[0]->GetBufferPointer(), b[0]->GetBufferSize(), 0, &vs)); Q(d->CreatePixelShader(b[1]->GetBufferPointer(), b[1]->GetBufferSize(), 0, &ps));
    Q(d->CreateComputeShader(b[2]->GetBufferPointer(), b[2]->GetBufferSize(), 0, &cs));
    D3D11_INPUT_ELEMENT_DESC il[] = { { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    ID3D11InputLayout *l; Q(d->CreateInputLayout(il, 2, b[0]->GetBufferPointer(), b[0]->GetBufferSize(), &l));
    float vb[] = { -1,-1, 1,1,1,1,  -1,3, 1,1,1,1,  3,-1, 1,1,1,1 }, cb[8] = { 0, 1, 0, 1, 0, 0, 0, 0 };
    D3D11_BUFFER_DESC bd = { sizeof vb, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER }; D3D11_SUBRESOURCE_DATA sd = { vb }; ID3D11Buffer *V, *C; Q(d->CreateBuffer(&bd, &sd, &V));
    bd = { sizeof cb, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE }; Q(d->CreateBuffer(&bd, 0, &C));
    ID3D11RenderTargetView *rt; Q(d->CreateRenderTargetView(t, 0, &rt)); D3D11_VIEWPORT vp = { 0, 0, 640, 480, 0, 1 }; UINT st = 24, of = 0;
    int rounds = argc > 1 ? atoi(argv[1]) : 50, wrong = 0; LARGE_INTEGER t0, t1, fr; QueryPerformanceFrequency(&fr); QueryPerformanceCounter(&t0);
    for (int i = 0; i < rounds; i++) {
        D3D11_MAPPED_SUBRESOURCE m; Q(c->Map(C, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); cb[0] = i & 1; cb[2] = (i >> 1) & 1; memcpy(m.pData, cb, sizeof cb); c->Unmap(C, 0);
        c->OMSetRenderTargets(1, &rt, 0); c->RSSetViewports(1, &vp); c->IASetInputLayout(l); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); c->IASetVertexBuffers(0, 1, &V, &st, &of);
        c->VSSetShader(vs, 0, 0); c->PSSetShader(ps, 0, 0); c->VSSetConstantBuffers(0, 1, &C); c->PSSetConstantBuffers(0, 1, &C); c->Draw(3, 0);
        if (count(t, 0xff00ff00 | (i & 1 ? 0xff0000 : 0) | ((i >> 1) & 1 ? 0xff : 0), &first) != 640 * 480) wrong++;
    }
    QueryPerformanceCounter(&t1); char w[90]; snprintf(w, sizeof w, "%d drawings with shaders, %.2f ms each", rounds, 1000. * (t1.QuadPart - t0.QuadPart) / fr.QuadPart / (rounds ? rounds : 1)); say(w, !wrong);
    const int N = 65536; unsigned *in = (unsigned *)malloc(N * 4); for (int i = 0; i < N; i++) in[i] = i * 7 + 5;
    bd = { (UINT)N * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 }; sd = { in }; ID3D11Buffer *I, *O, *R; Q(d->CreateBuffer(&bd, &sd, &I));
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS; Q(d->CreateBuffer(&bd, 0, &O)); bd = { (UINT)N * 4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ }; Q(d->CreateBuffer(&bd, 0, &R));
    ID3D11ShaderResourceView *sv; ID3D11UnorderedAccessView *uv; Q(d->CreateShaderResourceView(I, 0, &sv)); Q(d->CreateUnorderedAccessView(O, 0, &uv));
    c->CSSetShader(cs, 0, 0); c->CSSetShaderResources(0, 1, &sv); c->CSSetUnorderedAccessViews(0, 1, &uv, 0); c->Dispatch(N / 64, 1, 1); c->CopyResource(R, O);
    D3D11_MAPPED_SUBRESOURCE m; Q(c->Map(R, 0, D3D11_MAP_READ, 0, &m)); int no = 0; for (int i = 0; i < N; i++) no += ((unsigned *)m.pData)[i] != in[i] * 3 + i; c->Unmap(R, 0);
    say("65536 numbers computed", !no);
    share(false); share(true);
    c->ClearState(); c->Flush(); d1->Release(); c->Release(); ID3D11Device *d2; Q(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &d2, 0, 0)); say("second device made and closed", d2->Release() == 0);
    printf("%s\n", bad ? "SOME CHECKS FAILED" : "ALL RIGHT"); return bad ? 1 : 0;
}
