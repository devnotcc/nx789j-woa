// The Vulkan driver file Windows' Vulkan loader opens, in ARM64 and in x64 programs (ARM64X): hands over to the build that fits.
#include <windows.h>
#include <wchar.h>
#if defined(__arm64ec__)
#define FILE_ L"nxvk64.dll"
#elif defined(__i386__)
#define FILE_ L"nxvk32.dll"
#else
#define FILE_ L"nxvk.dll"
#endif
typedef void (*ANY)(void);
static HMODULE gMe, gVk; static INIT_ONCE gOnce = INIT_ONCE_STATIC_INIT;
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { (void)r; if (why == DLL_PROCESS_ATTACH) { gMe = h; DisableThreadLibraryCalls(h); } return TRUE; }
static BOOL CALLBACK load(PINIT_ONCE o, PVOID p, PVOID *c)
{
    WCHAR f[MAX_PATH]; DWORD n = GetModuleFileNameW(gMe, f, MAX_PATH); WCHAR *s; (void)o; (void)p; (void)c;
    if (!n || n >= MAX_PATH || !(s = wcsrchr(f, L'\\')) || s + 1 + wcslen(FILE_) >= f + MAX_PATH) return TRUE;
    wcscpy(s + 1, FILE_); gVk = LoadLibraryExW(f, NULL, LOAD_WITH_ALTERED_SEARCH_PATH); return TRUE;
}
static ANY get(const char *n) { InitOnceExecuteOnce(&gOnce, load, NULL, NULL); return gVk ? (ANY)(void *)GetProcAddress(gVk, n) : NULL; }
__declspec(dllexport) ANY __stdcall vk_icdGetInstanceProcAddr(void *i, const char *n) { ANY (__stdcall *f)(void *, const char *) = (void *)get("vk_icdGetInstanceProcAddr"); return f ? f(i, n) : NULL; }
__declspec(dllexport) ANY __stdcall vk_icdGetPhysicalDeviceProcAddr(void *i, const char *n) { ANY (__stdcall *f)(void *, const char *) = (void *)get("vk_icdGetPhysicalDeviceProcAddr"); return f ? f(i, n) : NULL; }
__declspec(dllexport) int __stdcall vk_icdNegotiateLoaderICDInterfaceVersion(unsigned *v) { int (__stdcall *f)(unsigned *) = (void *)get("vk_icdNegotiateLoaderICDInterfaceVersion"); return f ? f(v) : -3; }
