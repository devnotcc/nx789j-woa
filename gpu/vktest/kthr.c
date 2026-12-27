// kthr [seconds]: CPU use of the threads inside "System" by driver, context switches per second (who wakes the phone), top user processes' switches
#include <windows.h>
#include <winternl.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { LARGE_INTEGER k, u, c; ULONG w; PVOID start; CLIENT_ID id; LONG pr, bp; ULONG sw, st, wr; } T;
typedef struct { ULONG next, nt; LARGE_INTEGER r[3], c, u, k; UNICODE_STRING name; LONG bp; HANDLE pid, ppid; ULONG hc, sid; ULONG_PTR key; SIZE_T vm[12]; LARGE_INTEGER io[6]; T t[1]; } P;
typedef struct { DWORD tid, sw; long long k; } O;
static BYTE *snap(void) { ULONG n = 8 << 20, g; BYTE *b = malloc(n); NtQuerySystemInformation(5, b, n, &g); return b; }
int main(int c, char **v)
{
    int S = c > 1 ? atoi(v[1]) : 10; HANDLE tk; TOKEN_PRIVILEGES tp = { 1, { { { 0 }, SE_PRIVILEGE_ENABLED } } };
    OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &tk); LookupPrivilegeValueA(0, "SeDebugPrivilege", &tp.Privileges[0].Luid); AdjustTokenPrivileges(tk, 0, &tp, 0, 0, 0);
    static PVOID base[1024]; DWORD need; EnumDeviceDrivers(base, sizeof(base), &need); int nb = need / 8;
    BYTE *a = snap(); Sleep(S * 1000); BYTE *b = snap(); static struct { char n[80]; double ms, sw; } r[4000]; int n = 0;
    for (P *q = (P *)b;; q = (P *)((BYTE *)q + q->next)) {
        P *o = (P *)a; for (;; o = (P *)((BYTE *)o + o->next)) { if (o->pid == q->pid) break; if (!o->next) { o = 0; break; } }
        if (o && q->pid) for (ULONG i = 0; i < q->nt; i++) for (ULONG j = 0; j < o->nt; j++) if (o->t[j].id.UniqueThread == q->t[i].id.UniqueThread) {
            double ms = (q->t[i].k.QuadPart - o->t[j].k.QuadPart + q->t[i].u.QuadPart - o->t[j].u.QuadPart) / 1e4, sw = q->t[i].sw - o->t[j].sw; char nm[80];
            if ((ULONG_PTR)q->pid == 4) { ULONG_PTR s = (ULONG_PTR)q->t[i].start, best = 0; for (int k = 0; k < nb; k++) if ((ULONG_PTR)base[k] <= s && (ULONG_PTR)base[k] > best) best = (ULONG_PTR)base[k]; char m[60] = "?"; if (best) GetDeviceDriverBaseNameA((PVOID)best, m, 60); snprintf(nm, 80, "System %s+%llx", m, (unsigned long long)(s - best)); }
            else snprintf(nm, 80, "%.*ls %llu", q->name.Length / 2, q->name.Buffer, (unsigned long long)(ULONG_PTR)q->pid);
            int k; for (k = 0; k < n; k++) if (!strcmp(r[k].n, nm)) break; if (k == n && n < 4000) strcpy(r[n++].n, nm); r[k].ms += ms; r[k].sw += sw; break; }
        if (!q->next) break;
    }
    for (int i = 0; i < 26; i++) { int b2 = 0; for (int k = 1; k < n; k++) if (r[k].sw + r[k].ms * 5 > r[b2].sw + r[b2].ms * 5) b2 = k; printf("%-46s %5.2f%% of a core %6.0f switches/s\n", r[b2].n, r[b2].ms / S / 10, r[b2].sw / S); r[b2].sw = r[b2].ms = -1; }
}
