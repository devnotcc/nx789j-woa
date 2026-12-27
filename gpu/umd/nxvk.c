#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vulkan/vulkan.h>
#include "nxvk.h"
// From the driver's own folder, never from the search path. Stays loaded for the life of the process: its connection to
// the GPU belongs to the process anyway.
bool nxvk_open(NXVK *vk)
{
    static NXVK g;
    static SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    if (!g.dll) {
        wchar_t p[MAX_PATH], *s;
        HMODULE me = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&nxvk_open, &me);
        DWORD n = me ? GetModuleFileNameW(me, p, MAX_PATH) : 0;
        if (n && n < MAX_PATH - 12 && (s = wcsrchr(p, L'\\')) != NULL) {
#if defined(__arm64ec__) || defined(__x86_64__)
            wcscpy(s + 1, L"nxvk64.dll");
#elif defined(__i386__)
            wcscpy(s + 1, L"nxvk32.dll");
#else
            wcscpy(s + 1, L"nxvk.dll");
#endif
            HMODULE d = LoadLibraryExW(p, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (d) {
                NXVK t = { .dll = d };
                t.gipa = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(d, "vk_icdGetInstanceProcAddr");
                t.import_next = (void *)GetProcAddress(d, "nx_import_next");
                t.memory_name = (void *)GetProcAddress(d, "nx_memory_name");
                if (t.gipa && t.import_next && t.memory_name) g = t; else FreeLibrary(d);
            }
        }
    }
    *vk = g;
    ReleaseSRWLockExclusive(&lock);
    return vk->dll != NULL;
}
