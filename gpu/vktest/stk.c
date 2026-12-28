// stk <process name> <out>: where every thread of a 32-bit program stands and its callers (return addresses on the stack that follow a call)
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
static HMODULE M[600]; static MODULEINFO I[600]; static char N[600][40]; static DWORD nm; static HANDLE p;
static int in(DWORD a) { for (DWORD i = 0; i < nm; i++) if (a >= (DWORD64)I[i].lpBaseOfDll && a < (DWORD64)I[i].lpBaseOfDll + I[i].SizeOfImage) return i; return -1; }
static int call(DWORD a) { unsigned char b[7]; SIZE_T r; if (!ReadProcessMemory(p, (void *)(DWORD64)(a - 7), b, 7, &r)) return 0;
    return b[2] == 0xE8 || (b[5] == 0xFF && (b[6] & 0x38) == 0x10) || (b[4] == 0xFF && (b[5] & 0x38) == 0x10) || (b[1] == 0xFF && (b[2] & 0x38) == 0x10) || (b[0] == 0xFF && (b[1] & 0x38) == 0x10) || (b[3] == 0xFF && (b[4] & 0x38) == 0x10); }
int main(int c, char **v)
{
    DWORD pid = 0; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS | TH32CS_SNAPTHREAD, 0); PROCESSENTRY32 e = { sizeof(e) };
    for (BOOL k = Process32First(s, &e); k; k = Process32Next(s, &e)) if (!_stricmp(e.szExeFile, v[1])) pid = e.th32ProcessID;
    p = OpenProcess(PROCESS_ALL_ACCESS, 0, pid); if (!p) { printf("no process %lu\n", GetLastError()); return 1; }
    EnumProcessModulesEx(p, M, sizeof(M), &nm, LIST_MODULES_32BIT); nm /= sizeof(HMODULE); if (nm > 600) nm = 600;
    for (DWORD i = 0; i < nm; i++) { GetModuleInformation(p, M[i], &I[i], sizeof(I[i])); GetModuleBaseNameA(p, M[i], N[i], 40); }
    FILE *o = fopen(v[2], "w"); THREADENTRY32 t = { sizeof(t) };
    for (BOOL k = Thread32First(s, &t); k; k = Thread32Next(s, &t)) { if (t.th32OwnerProcessID != pid) continue;
        HANDLE h = OpenThread(THREAD_ALL_ACCESS, 0, t.th32ThreadID); if (!h) continue;
        WOW64_CONTEXT x = { 0 }; x.ContextFlags = WOW64_CONTEXT_FULL; SuspendThread(h);
        PWSTR d = 0; GetThreadDescription(h, &d); FILETIME a, b, kt, ut; GetThreadTimes(h, &a, &b, &kt, &ut);
        if (Wow64GetThreadContext(h, &x)) { static DWORD w[16384]; SIZE_T r = 0; int i = in(x.Eip), n = 0;
            fprintf(o, "T %lu %ls %llu ms eax %lx: %s+%lx |", t.th32ThreadID, d ? d : L"", (((ULONG64)ut.dwHighDateTime << 32 | ut.dwLowDateTime) + kt.dwLowDateTime) / 10000, x.Eax, i < 0 ? "?" : N[i], i < 0 ? x.Eip : x.Eip - (DWORD)(DWORD64)I[i].lpBaseOfDll);
            for (DWORD z = sizeof(w); z >= 4096 && !ReadProcessMemory(p, (void *)(DWORD64)x.Esp, w, z, &r); z /= 2) r = 0;
            for (DWORD q = 0; q < r / 4 && n < 45; q++) if ((i = in(w[q])) >= 0 && call(w[q])) { fprintf(o, " %s+%lx", N[i], w[q] - (DWORD)(DWORD64)I[i].lpBaseOfDll); n++; }
            fprintf(o, "\n"); }
        ResumeThread(h); CloseHandle(h); }
    fclose(o); return 0;
}
