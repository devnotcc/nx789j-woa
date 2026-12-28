// stk32.exe <process id> [threads]: where the busiest threads of a 32-bit program stand (module+offset found on their stacks). Only looks.
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <algorithm>
int main(int c, char **v) {
    DWORD pid = atoi(v[1]); int want = c > 2 ? atoi(v[2]) : 3;
    HANDLE p = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid); if (!p) { printf("open %lu\n", GetLastError()); return 1; }
    std::vector<MODULEENTRY32> m; MODULEENTRY32 e = {sizeof(e)}; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    for (BOOL b = Module32First(s, &e); b; b = Module32Next(s, &e)) m.push_back(e);
    struct T { DWORD id; ULONGLONG t; }; std::vector<T> t; THREADENTRY32 h = {sizeof(h)}; s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    for (BOOL b = Thread32First(s, &h); b; b = Thread32Next(s, &h)) if (h.th32OwnerProcessID == pid) { HANDLE x = OpenThread(THREAD_QUERY_INFORMATION, FALSE, h.th32ThreadID); FILETIME a, q, k, u; if (x && GetThreadTimes(x, &a, &q, &k, &u)) t.push_back({h.th32ThreadID, (ULONGLONG(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (ULONGLONG(u.dwHighDateTime) << 32 | u.dwLowDateTime)}); if (x) CloseHandle(x); }
    std::sort(t.begin(), t.end(), [](const T &a, const T &b) { return a.t > b.t; });
    for (int i = 0; i < want && i < (int)t.size(); i++) {
        HANDLE x = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME | THREAD_QUERY_INFORMATION, FALSE, t[i].id); CONTEXT r = {}; r.ContextFlags = CONTEXT_FULL; SuspendThread(x); BOOL ok = GetThreadContext(x, &r);
        static DWORD st[6000]; SIZE_T got = 0; for (SIZE_T n = sizeof(st); ok && n >= 4096 && !ReadProcessMemory(p, (void*)(size_t)r.Esp, st, n, &got); n -= 4096) got = 0; ResumeThread(x);
        printf("thread %lu, %llu ms, eip %lx\n", t[i].id, t[i].t / 10000, r.Eip); int k = 0; char last[80] = "";
        for (size_t j = 0; j < got / 4 && k < 45; j++) for (auto &a : m) { DWORD o = st[j] - (DWORD)(size_t)a.modBaseAddr; if (o >= 0x1000 && o < a.modBaseSize) { char l[80]; snprintf(l, 80, "%s+%lx", a.szModule, o); if (strcmp(l, last)) { printf("  %4zx %s", j * 4, l); if (++k % 4 == 0) printf("\n"); } strcpy(last, l); break; } }
        printf("\n"); }
}
