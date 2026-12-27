// samp <pid> [ms]: where the threads of a program spend time (ARM64): instruction and frame-chain addresses as module+offset
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static HMODULE M[256]; static MODULEINFO I[256]; static char N[256][64]; static DWORD nm;
static void name(DWORD64 a, char *o) { for (DWORD i = 0; i < nm; i++) if (a >= (DWORD64)I[i].lpBaseOfDll && a < (DWORD64)I[i].lpBaseOfDll + I[i].SizeOfImage) { sprintf(o, "%s+%llx", N[i], a - (DWORD64)I[i].lpBaseOfDll); return; } sprintf(o, "?%llx", a); }
static struct { char s[700]; int n; } T[4000]; static int nt;
static int cmp(const void *a, const void *b) { return ((int *)((char *)b + 700))[0] - ((int *)((char *)a + 700))[0]; }
int main(int c, char **v)
{
    DWORD pid = atoi(v[1]), ms = c > 2 ? atoi(v[2]) : 3000; HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, 0, pid), t[64]; DWORD id[64], n = 0; ULONG64 k0[64];
    if (!p) { printf("no process %lu\n", GetLastError()); return 1; }
    EnumProcessModules(p, M, sizeof(M), &nm); nm /= sizeof(HMODULE); if (nm > 256) nm = 256; for (DWORD i = 0; i < nm; i++) { GetModuleInformation(p, M[i], &I[i], sizeof(I[i])); GetModuleBaseNameA(p, M[i], N[i], 64); }
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 e = { sizeof(e) }; for (BOOL b = Thread32First(s, &e); b && n < 64; b = Thread32Next(s, &e)) if (e.th32OwnerProcessID == pid) { t[n] = OpenThread(THREAD_ALL_ACCESS, 0, e.th32ThreadID); id[n] = e.th32ThreadID; QueryThreadCycleTime(t[n], &k0[n]); n++; }
    DWORD end = GetTickCount() + ms; int total = 0; ULONG64 last[64]; memcpy(last, k0, sizeof(last));
    while (GetTickCount() < end) { Sleep(1); for (DWORD i = 0; i < n; i++) { ULONG64 k; QueryThreadCycleTime(t[i], &k); last[i] = k; CONTEXT x = { 0 }; x.ContextFlags = CONTEXT_FULL;
        if (SuspendThread(t[i]) == (DWORD)-1) continue; char o[700] = "", q[100]; if (GetThreadContext(t[i], &x)) { name(x.Pc, q); sprintf(o, "%lu %s", id[i], q); if (x.Lr) { name(x.Lr, q); strcat(o, " <"); strcat(o, q); } DWORD64 f = x.Fp, w[2]; SIZE_T r; for (int d = 0; d < 9 && f && ReadProcessMemory(p, (void *)f, w, 16, &r) && w[1]; d++) { name(w[1], q); strcat(o, " <"); strcat(o, q); if (w[0] <= f) break; f = w[0]; } }
        ResumeThread(t[i]); if (!o[0]) continue; total++; int j = 0; while (j < nt && strcmp(T[j].s, o)) j++; if (j == nt) { if (nt == 4000) continue; nt++; strcpy(T[j].s, o); } T[j].n++; } }
    for (DWORD i = 0; i < n; i++) { ULONG64 k; QueryThreadCycleTime(t[i], &k); if (k - k0[i] > 1000000) printf("thread %lu: %.0f Mcycles\n", id[i], (k - k0[i]) / 1e6); }
    qsort(T, nt, sizeof(T[0]), cmp); printf("%d samples\n", total); for (int i = 0; i < nt; i++) printf("%5d %s\n", T[i].n, T[i].s); return 0;
}
