// vmap32.exe <process id>: what fills a 32-bit program's addresses. Only looks.
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <map>
#include <string>
#include <vector>
#include <algorithm>
int main(int c, char **v) {
    HANDLE p = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, atoi(v[1])); if (!p) { printf("open %lu\n", GetLastError()); return 1; }
    struct A { DWORD base; size_t size, com; DWORD type, prot; }; std::map<DWORD, A> al; MEMORY_BASIC_INFORMATION m; size_t fre = 0, big = 0;
    for (size_t a = 0x10000; a < 0xffff0000u && VirtualQueryEx(p, (void*)a, &m, sizeof(m)); ) { if (m.State == MEM_FREE) { fre += m.RegionSize; big = std::max<size_t>(big, m.RegionSize); }
        else { auto &x = al[(DWORD)(size_t)m.AllocationBase]; x.base = (DWORD)(size_t)m.AllocationBase; x.size += m.RegionSize; if (m.State == MEM_COMMIT) x.com += m.RegionSize; x.type = m.Type; x.prot = m.AllocationProtect; }
        size_t n = (size_t)m.BaseAddress + m.RegionSize; if (n <= a) break; a = n; }
    printf("free %zu MB, largest free piece %zu MB\n", fre >> 20, big >> 20);
    std::map<std::string, std::pair<size_t, std::pair<size_t, int>>> g; std::map<std::string, size_t> img;
    for (auto &k : al) { auto &x = k.second; char s[90], f[260] = ""; size_t q = 1; while (q < x.size) q <<= 1;
        const char *t = x.type == MEM_IMAGE ? "files of code" : x.type == MEM_MAPPED ? "mapped" : "private";
        if (x.type == MEM_IMAGE) { GetMappedFileNameA(p, (void*)(size_t)x.base, f, 260); const char *b = strrchr(f, '\\'); img[b ? b + 1 : f] += x.size; snprintf(s, 90, "%s", t); }
        else snprintf(s, 90, "%-8s prot %-4lx up to %6zu kB", t, x.prot, q >> 10);
        auto &r = g[s]; r.first += x.size; r.second.first += x.com; r.second.second++; }
    std::vector<std::pair<size_t, std::string>> o; for (auto &k : g) { char s[200]; snprintf(s, 200, "%5zu MB (used %5zu) in %5d pieces: %s", k.second.first >> 20, k.second.second.first >> 20, k.second.second.second, k.first.c_str()); o.push_back({k.second.first, s}); }
    std::sort(o.rbegin(), o.rend()); for (size_t i = 0; i < o.size() && i < 26; i++) printf("%s\n", o[i].second.c_str());
    std::map<size_t, int> e; for (auto &k : al) if (k.second.type != MEM_IMAGE && k.second.size > (4u << 20)) e[k.second.size >> 10]++; printf("sizes over 4 MB (kB x count):"); for (auto &k : e) printf(" %zux%d", k.first, k.second); printf("\n");
    std::vector<std::pair<size_t, std::string>> w; for (auto &k : img) w.push_back({k.second, k.first}); std::sort(w.rbegin(), w.rend()); printf("largest files:"); for (size_t i = 0; i < 12 && i < w.size(); i++) printf(" %s %zu,", w[i].second.c_str(), w[i].first >> 20); printf("\n");
}
