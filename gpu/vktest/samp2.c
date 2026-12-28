// samp2 <file with a thread id in its first line> <seconds> <out>: every ms the ARM64 side of one thread of csgo: time, cycles used since, place and callers
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static HMODULE M[512]; static MODULEINFO I[512]; static char N[512][40]; static DWORD nm;
static void name(DWORD64 a, char *o) { for (DWORD i = 0; i < nm; i++) if (a >= (DWORD64)I[i].lpBaseOfDll && a < (DWORD64)I[i].lpBaseOfDll + I[i].SizeOfImage) { sprintf(o, "%s+%llx", N[i], a - (DWORD64)I[i].lpBaseOfDll); return; } sprintf(o, "?%llx", a >> 16); }
int main(int c, char **v)
{
    DWORD tid = 0; FILE *g; for (int i = 0; i < 600 && !tid; i++) { if ((g = fopen(v[1], "r"))) { if (fscanf(g, "cs %lu", &tid) != 1) tid = 0; fclose(g); } if (!tid) Sleep(100); }
    HANDLE t = OpenThread(THREAD_ALL_ACCESS, 0, tid); if (!t) { printf("no thread %lu %lu\n", tid, GetLastError()); return 1; }
    HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, 0, GetProcessIdOfThread(t)); if (!p) return 2;
    EnumProcessModulesEx(p, M, sizeof(M), &nm, LIST_MODULES_ALL); nm /= sizeof(HMODULE); if (nm > 512) nm = 512; for (DWORD i = 0; i < nm; i++) { GetModuleInformation(p, M[i], &I[i], sizeof(I[i])); GetModuleBaseNameA(p, M[i], N[i], 40); }
    FILE *o = fopen(v[3], "w"); setvbuf(o, 0, _IOFBF, 1 << 20); fprintf(o, "modules %lu\n", nm); SetThreadPriority(GetCurrentThread(), 15);
    ULONG64 end = GetTickCount64() + atoi(v[2]) * 1000, k0 = 0; LARGE_INTEGER fr, q; QueryPerformanceFrequency(&fr);
    while (GetTickCount64() < end) { Sleep(1); ULONG64 k = 0; QueryThreadCycleTime(t, &k); FILETIME a, b, kt, ut; GetThreadTimes(t, &a, &b, &kt, &ut);
        CONTEXT x = { 0 }; x.ContextFlags = CONTEXT_FULL; if (SuspendThread(t) == (DWORD)-1) break;
        char l[900], n[100]; l[0] = 0; if (GetThreadContext(t, &x)) { name(x.Pc, n); strcpy(l, n); name(x.Lr, n); strcat(l, " "); strcat(l, n); DWORD64 f = x.Fp, w[2]; SIZE_T r; for (int d = 0; d < 7 && f && ReadProcessMemory(p, (void *)f, w, 16, &r) && w[1]; d++) { name(w[1], n); strcat(l, " "); strcat(l, n); if (w[0] <= f) break; f = w[0]; } }
        ResumeThread(t); QueryPerformanceCounter(&q); fprintf(o, "%.1f %.2f %lu %s\n", q.QuadPart * 1000.0 / fr.QuadPart, (k - k0) / 1e6, kt.dwLowDateTime / 10000, l); k0 = k; }
    fclose(o); return 0;
}
