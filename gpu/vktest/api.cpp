// which graphics interfaces find the GPU
#define INITGUID
#include <windows.h>
#include <d3d9.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <GL/gl.h>
#include <stdio.h>
int main(int argc, char **argv) {
    printf("%u-bit program\n", (unsigned)sizeof(void *) * 8); fflush(stdout);
    HWND w = CreateWindowA("STATIC", "t", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200, 0, 0, 0, 0);
    if (argc < 2) { ID3D11Device *d = 0; D3D_FEATURE_LEVEL f = (D3D_FEATURE_LEVEL)0; HRESULT h = D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &d, &f, 0); IDXGIDevice *x; IDXGIAdapter *a; DXGI_ADAPTER_DESC e = {}; if (d && !d->QueryInterface(IID_IDXGIDevice, (void **)&x) && !x->GetAdapter(&a)) a->GetDesc(&e); printf("Direct3D 11: %08lx level %x \"%ls\"\n", h, f, e.Description); fflush(stdout); }
    { IDirect3D9 *(WINAPI *c)(UINT) = (IDirect3D9 *(WINAPI *)(UINT))(void *)GetProcAddress(LoadLibraryA("d3d9.dll"), "Direct3DCreate9"); IDirect3D9 *d = c ? c(D3D_SDK_VERSION) : 0; HRESULT h = E_FAIL; D3DADAPTER_IDENTIFIER9 id = {}; D3DCAPS9 cp = {}; if (d) { d->GetAdapterIdentifier(0, 0, &id); d->GetDeviceCaps(0, D3DDEVTYPE_HAL, &cp); D3DPRESENT_PARAMETERS p = {}; p.Windowed = 1; p.SwapEffect = D3DSWAPEFFECT_DISCARD; p.hDeviceWindow = w; IDirect3DDevice9 *v = 0; h = d->CreateDevice(0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &p, &v); if (v) h = v->Present(0, 0, 0, 0); } printf("Direct3D 9: %08lx \"%s\" driver %s pixel shader %lx\n", h, id.Description, id.Driver, cp.PixelShaderVersion); fflush(stdout); }
    if (argc < 2) { HMODULE m = LoadLibraryA("d3d12.dll"); PFN_D3D12_CREATE_DEVICE c = (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(m, "D3D12CreateDevice"); ID3D12Device *d = 0; HRESULT h = c ? c(0, D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, (void **)&d) : E_FAIL; printf("Direct3D 12: %08lx\n", h); fflush(stdout); }
    { HDC dc = GetDC(w); PIXELFORMATDESCRIPTOR p = { sizeof(p), 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 }; int i = ChoosePixelFormat(dc, &p); SetPixelFormat(dc, i, &p); HGLRC g = wglCreateContext(dc); wglMakeCurrent(dc, g); printf("OpenGL: \"%s\" %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION)); }
    puts("END"); return 0; }
