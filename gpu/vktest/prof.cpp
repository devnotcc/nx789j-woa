// prof32.exe <process id> [seconds] [samples of the busiest n threads]: how busy each thread is, and which modules are on top of its stack. Only looks.
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <map>
#include <string>
#include <algorithm>
static ULONGLONG tm(HANDLE x) { FILETIME a, q, k, u; GetThreadTimes(x, &a, &q, &k, &u); return (ULONGLONG(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (ULONGLONG(u.dwHighDateTime) << 32 | u.dwLowDateTime); }
int main(int c, char **v) {
    DWORD pid = atoi(v[1]); int sec = c > 2 ? atoi(v[2]) : 3, top = c > 3 ? atoi(v[3]) : 4;
    HANDLE p = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid); if (!p) { printf("open %lu\n", GetLastError()); return 1; }
    std::vector<MODULEENTRY32> m; MODULEENTRY32 e = {sizeof(e)}; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    for (BOOL b = Module32First(s, &e); b; b = Module32Next(s, &e)) m.push_back(e);
    struct T { DWORD id; HANDLE h; ULONGLONG t, d; }; std::vector<T> t; THREADENTRY32 h = {sizeof(h)}; s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    for (BOOL b = Thread32First(s, &h); b; b = Thread32Next(s, &h)) if (h.th32OwnerProcessID == pid) { HANDLE x = OpenThread(THREAD_ALL_ACCESS, FALSE, h.th32ThreadID); if (x) t.push_back({h.th32ThreadID, x, tm(x), 0}); }
    ULONGLONG q0 = GetTickCount64(); Sleep(sec * 1000); ULONGLONG el = GetTickCount64() - q0; for (auto &x : t) x.d = tm(x.h) - x.t;
    std::sort(t.begin(), t.end(), [](const T &a, const T &b) { return a.d > b.d; });
    for (int i = 0; i < 12 && i < (int)t.size(); i++) printf("thread %5lu busy %4.0f %%\n", t[i].id, t[i].d / 100.0 / el);
    static DWORD st[1024];
    for (int i = 0; i < top && i < (int)t.size(); i++) {
        std::map<std::string, int> g, f; int n = 0;
        for (; n < 300; n++) {
            CONTEXT r = {}; r.ContextFlags = CONTEXT_CONTROL; ULONGLONG a0 = tm(t[i].h); Sleep(3); SuspendThread(t[i].h); BOOL ok = GetThreadContext(t[i].h, &r); SIZE_T got = 0; if (ok) ReadProcessMemory(p, (void*)(size_t)r.Esp, st, sizeof(st), &got); ResumeThread(t[i].h); (void)a0;
            if (getenv("PROF_RAW")) { for (size_t j = 0, w = 0; j < got / 4 && w < 7; j++) for (auto &a : m) { DWORD o = st[j] - (DWORD)(size_t)a.modBaseAddr; if (o >= 0x1000 && o < a.modBaseSize) { if (!strcmp(a.szModule, "nxd932.dll") || !strcmp(a.szModule, "nxd3d32.dll") || !strcmp(a.szModule, "d3d9.dll") || !strcmp(a.szModule, "nxvk32.dll")) { printf("%s%s+%lx", w ? " " : "RAW ", a.szModule, o); w++; } break; } } printf("\n"); continue; }
            std::string last, chain; int k = 0;
            for (size_t j = 0; j < got / 4 && k < 5; j++) for (auto &a : m) { DWORD o = st[j] - (DWORD)(size_t)a.modBaseAddr; if (o >= 0x1000 && o < a.modBaseSize) { if (last != a.szModule) { last = a.szModule; if (k++) chain += " < "; chain += last; } if (k <= 3) { char l[90]; snprintf(l, 90, "%s+%lx", a.szModule, o & ~0xfful); if (!strstr(a.szModule, "ntdll") && !strstr(a.szModule, "ucrt")) f[l]++; } break; }
            }
            g[chain]++;
        }
        printf("== thread %lu, %d samples\n", t[i].id, n);
        auto show = [&](std::map<std::string, int> &x, int cnt) { std::vector<std::pair<int, std::string>> o; for (auto &k : x) o.push_back({k.second, k.first}); std::sort(o.rbegin(), o.rend()); for (int k = 0; k < cnt && k < (int)o.size(); k++) printf("  %3d %s\n", o[k].first, o[k].second.c_str()); };
        show(g, 9); printf("  --\n"); show(f, 10);
    }
}
