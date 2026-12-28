// etwcs <nx_frames.log> <start s after "cs" line> <seconds> <etl>: records scheduling + samples with stacks, then shows what the CS thread did in the slow frames.
#define INITGUID
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const GUID gPerf={0xce1dbfb4,0x137e,0x4da6,{0x87,0xb0,0x3f,0x59,0xaa,0x10,0x2c,0xbc}}, gThr={0x3d6fa8d1,0xfe05,0x11d0,{0x9d,0xda,0,0xc0,0x4f,0xd7,0xba,0x7c}}, gStk={0xdef2fe46,0x7bd6,0x4b80,{0xbd,0x94,0xf5,0x7f,0xe2,0x0d,0x0c,0xe3}};
static const GUID gSysCtl={0x9e814aad,0x3204,0x11d2,{0x9a,0x82,0,0x60,0x08,0xa8,0x69,0x39}};
typedef struct { ULONG64 b, e; char n[40]; } MOD; static MOD K[1024], U[600]; static int nk, nu;
static void nm(ULONG64 a, char *o) { MOD *m = a >> 63 ? K : U; int n = a >> 63 ? nk : nu; for (int i = 0; i < n; i++) if (a >= m[i].b && a < m[i].e) { sprintf(o, "%s+%llx", m[i].n, a - m[i].b); return; } strcpy(o, a >> 63 ? "K?" : "jit"); }
static DWORD cs, mainT; static LARGE_INTEGER fr; static struct { ULONG64 a, b; } F[4000]; static int nf;
static int slow(ULONG64 t) { double ms = t * 1000.0 / fr.QuadPart; for (int i = 0; i < nf; i++) if (ms >= F[i].a && ms <= F[i].b) return i; return -1; }
typedef struct { ULONG64 t; char k; int a, b, cpu; } EV; static EV *E; static int ne;
typedef struct { ULONG64 t; DWORD tid; int n; ULONG64 s[40]; } ST; static ST *S; static int ns; static ULONG64 total[4];
static void WINAPI rec(EVENT_RECORD *r) {
  UCHAR op = r->EventHeader.EventDescriptor.Opcode; BYTE *d = r->UserData; USHORT l = r->UserDataLength; ULONG64 t = r->EventHeader.TimeStamp.QuadPart; int cpu = r->BufferContext.ProcessorNumber;
  if (ne > 3999990 || ns > 399990) return;
  if (IsEqualGUID(&r->EventHeader.ProviderId, &gPerf) && op == 46 && l >= 16) { total[0]++; if (*(DWORD *)(d + 8) == cs) E[ne++] = (EV){ t, 'S', 0, 0, cpu }; }
  else if (IsEqualGUID(&r->EventHeader.ProviderId, &gThr) && op == 36 && l >= 16) { total[1]++; if (*(DWORD *)d == cs) E[ne++] = (EV){ t, 'I', 0, *(DWORD *)(d + 4), cpu }; if (*(DWORD *)(d + 4) == cs) E[ne++] = (EV){ t, 'O', d[12] | d[14] << 8, *(DWORD *)d, cpu }; }
  else if (IsEqualGUID(&r->EventHeader.ProviderId, &gThr) && op == 50 && l >= 4) { if (*(DWORD *)d == cs) E[ne++] = (EV){ t, 'R', 0, r->EventHeader.ThreadId, cpu }; }
  else if (IsEqualGUID(&r->EventHeader.ProviderId, &gStk) && op == 32 && l >= 24) { total[2]++; if (*(DWORD *)(d + 12) == cs && slow(*(ULONG64 *)d) >= 0) { ST *s = &S[ns]; int n = (l - 16) / 8; if (n > 40) n = 40; s->t = *(ULONG64 *)d; s->tid = cs; s->n = n; memcpy(s->s, d + 16, n * 8); ns++; } }
}
static int ce(const void *a, const void *b) { ULONG64 x = ((EV *)a)->t, y = ((EV *)b)->t; return x < y ? -1 : x > y; }
static struct { char s[1500]; int n; double ms; } T[6000]; static int nt; static int ct(const void *a, const void *b) { double x = *(double *)((char *)b + 1504), y = *(double *)((char *)a + 1504); return x < y ? -1 : x > y; }
static void add(const char *s, double ms) { int j = 0; while (j < nt && strcmp(T[j].s, s)) j++; if (j == nt) { if (nt == 6000) return; strcpy(T[nt++].s, s); } T[j].n++; T[j].ms += ms; }
static void stack(ULONG64 t, char *o, const char *h) { strcpy(o, h); for (int i = 0; i < ns; i++) if (S[i].t == t) for (int k = 0; k < S[i].n && strlen(o) < 1300; k++) { char q[80]; nm(S[i].s[k], q); strcat(o, " "); strcat(o, q); } }
static struct { ULONG64 t, k; } Y[60000]; static volatile int ny, stopY; static HANDLE hT;
static DWORD WINAPI poll(void *x) { SetThreadPriority(GetCurrentThread(), 15); while (!stopY && ny < 59990) { LARGE_INTEGER q; ULONG64 k; Sleep(2); QueryPerformanceCounter(&q); if (QueryThreadCycleTime(hT, &k)) { Y[ny].t = q.QuadPart; Y[ny].k = k; ny++; } } return 0; }
static double mcyc(double a, double b) { ULONG64 x = 0, y = 0; for (int i = 0; i < ny; i++) { double ms = Y[i].t * 1000.0 / fr.QuadPart; if (ms < a || !x) x = Y[i].k; if (ms <= b) y = Y[i].k; } return y > x ? (y - x) / 1e6 : 0; }
static void leaf(double a, double b) { struct { char n[40]; int c; } H[40]; int nh = 0; for (int i = 0; i < ns; i++) { double ms = S[i].t * 1000.0 / fr.QuadPart; if (ms < a || ms > b || !S[i].n) continue; int smp = 0; for (int lo = 0, hi = ne - 1; lo <= hi; ) { int m = (lo + hi) / 2; if (E[m].t == S[i].t) { for (int z = m; z < ne && E[z].t == S[i].t; z++) smp |= E[z].k == 'S'; for (int z = m; z >= 0 && E[z].t == S[i].t; z--) smp |= E[z].k == 'S'; break; } if (E[m].t < S[i].t) lo = m + 1; else hi = m - 1; } if (!smp) continue; char q[90]; nm(S[i].s[0], q); char *p = strchr(q, '+'); if (p) *p = 0; int j = 0; while (j < nh && strcmp(H[j].n, q)) j++; if (j == nh) { if (nh == 40) continue; strcpy(H[nh].n, q); H[nh++].c = 0; } H[j].c++; } printf("   "); for (int j = 0; j < nh; j++) printf(" %s:%d", H[j].n, H[j].c); puts(""); }
int main(int c, char **v) {
  QueryPerformanceFrequency(&fr); HANDLE tk; OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &tk); const char *pr[] = { "SeSystemProfilePrivilege", "SeDebugPrivilege" }; for (int i = 0; i < 2; i++) { TOKEN_PRIVILEGES p = { 1 }; LookupPrivilegeValueA(0, pr[i], &p.Privileges[0].Luid); p.Privileges[0].Attributes = 2; AdjustTokenPrivileges(tk, 0, &p, 0, 0, 0); }
  for (int i = 0; i < 700 && !cs; i++) { FILE *g = fopen(v[1], "r"); if (g) { if (fscanf(g, "cs %lu main %lu", &cs, &mainT) != 2) cs = 0; fclose(g); } if (!cs) Sleep(100); }
  if (!cs) { puts("no thread"); return 1; } Sleep(atoi(v[2]) * 1000);
  static BYTE pb[sizeof(EVENT_TRACE_PROPERTIES) + 2048]; EVENT_TRACE_PROPERTIES *p = (void *)pb; TRACEHANDLE h = 0; DWORD e;
#define INIT memset(pb, 0, sizeof(pb)); p->Wnode.BufferSize = sizeof(pb); p->Wnode.Guid = gSysCtl; p->Wnode.ClientContext = 1; p->Wnode.Flags = WNODE_FLAG_TRACED_GUID; p->LoggerNameOffset = sizeof(*p); p->LogFileNameOffset = sizeof(*p) + 1024;
  INIT ControlTraceA(0, KERNEL_LOGGER_NAMEA, p, EVENT_TRACE_CONTROL_STOP);
  INIT p->BufferSize = 1024; p->MinimumBuffers = 48; p->MaximumBuffers = 96; p->LogFileMode = EVENT_TRACE_FILE_MODE_SEQUENTIAL; p->EnableFlags = EVENT_TRACE_FLAG_THREAD | EVENT_TRACE_FLAG_PROFILE | EVENT_TRACE_FLAG_CSWITCH | EVENT_TRACE_FLAG_DISPATCHER; strcpy((char *)pb + p->LogFileNameOffset, v[4]);
  e = StartTraceA(&h, KERNEL_LOGGER_NAMEA, p); if (e) { printf("start %lu\n", e); return 2; }
  CLASSIC_EVENT_ID id[2] = { { gPerf, 46 }, { gThr, 36 } }; e = TraceSetInformation(h, TraceStackTracingInfo, id, sizeof(id)); printf("stacks %lu\n", e);
  hT = OpenThread(THREAD_QUERY_INFORMATION, 0, cs); CloseHandle(CreateThread(0, 0, poll, 0, 0, 0)); Sleep(atoi(v[3]) * 1000); stopY = 1; HANDLE t = OpenThread(THREAD_QUERY_INFORMATION, 0, cs), P = t ? OpenProcess(PROCESS_ALL_ACCESS, 0, GetProcessIdOfThread(t)) : 0; HMODULE M[600]; DWORD n = 0;
  if (P && EnumProcessModulesEx(P, M, sizeof(M), &n, LIST_MODULES_ALL)) for (DWORD i = 0; i < n / sizeof(HMODULE) && i < 600; i++) { MODULEINFO mi; GetModuleInformation(P, M[i], &mi, sizeof(mi)); U[nu].b = (ULONG64)mi.lpBaseOfDll; U[nu].e = U[nu].b + mi.SizeOfImage; GetModuleBaseNameA(P, M[i], U[nu].n, 40); nu++; }
  LPVOID D[1024]; if (EnumDeviceDrivers(D, sizeof(D), &n)) for (DWORD i = 0; i < n / 8 && i < 1024; i++) { K[nk].b = (ULONG64)D[i]; K[nk].e = K[nk].b + 0x1200000; GetDeviceDriverBaseNameA(D[i], K[nk].n, 40); nk++; } for (int i = 0; i < nk; i++) for (int j = 0; j < nk; j++) if (K[j].b > K[i].b && K[j].b < K[i].e) K[i].e = K[j].b;
  INIT ControlTraceA(h, 0, p, EVENT_TRACE_CONTROL_STOP); printf("lost %lu buffers %lu mods %d %d\n", p->EventsLost, p->BuffersWritten, nu, nk);
  FILE *g = fopen(v[1], "r"); char ln[500]; while (g && fgets(ln, 500, g)) { char *q = strstr(ln, " at "); unsigned long long a, b; if (q && sscanf(q, " at %llu SLOW %llu", &a, &b) == 2 && nf < 4000) { F[nf].a = a - b; F[nf].b = a; nf++; } } if (g) fclose(g);
  DWORD two[2] = { cs, mainT }; for (int w = 0; w < 2; w++) { cs = two[w]; ne = ns = nt = 0; memset(T, 0, sizeof(T)); memset(total, 0, sizeof(total)); printf("\n===== %s thread\n", w ? "GAME" : "RENDER"); free(E); free(S);
  E = calloc(4000000, sizeof(EV)); S = calloc(400000, sizeof(ST)); EVENT_TRACE_LOGFILEA lf = { 0 }; lf.LogFileName = v[4]; lf.ProcessTraceMode = PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP; lf.EventRecordCallback = rec;
  TRACEHANDLE x = OpenTraceA(&lf); e = ProcessTrace(&x, 1, 0, 0); CloseTrace(x); printf("process %lu samples %llu switches %llu stacks %llu; ours %d/%d\n", e, total[0], total[1], total[2], ne, ns); qsort(E, ne, sizeof(EV), ce);
  double all[8] = { 0 }, sl[8] = { 0 };
  for (int f = -1; f < nf; f++) { double run = 0, ready = 0, wait = 0; int smp = 0, sw = 0, cpus[16] = { 0 }; ULONG64 last = 0, rdy = 0; int on = 0, wr = 0; ULONG64 outT = 0;
    for (int i = 0; i < ne; i++) { double ms = E[i].t * 1000.0 / fr.QuadPart; if (f >= 0 && (ms < F[f].a || ms > F[f].b)) { if (ms < F[f].a) { on = E[i].k == 'I' || (on && E[i].k != 'O'); } last = E[i].t; if (E[i].k == 'O') { outT = E[i].t; wr = E[i].a; } if (E[i].k == 'R') rdy = E[i].t; continue; }
      double dt = last ? (E[i].t - last) * 1000.0 / fr.QuadPart : 0; if (E[i].k == 'S') { smp++; cpus[E[i].cpu & 15]++; }
      if (E[i].k == 'O') { run += dt; sw++; outT = E[i].t; wr = E[i].a; rdy = 0; last = E[i].t; }
      else if (E[i].k == 'R') { wait += outT ? (E[i].t - outT) * 1000.0 / fr.QuadPart : 0; rdy = E[i].t; }
      else if (E[i].k == 'I') { ULONG64 z = rdy ? rdy : outT; double w = z ? (E[i].t - z) * 1000.0 / fr.QuadPart : 0; ready += w; last = E[i].t; if (f >= 0 && outT) { char o[1500], hd[90]; double wt = (E[i].t - outT) * 1000.0 / fr.QuadPart; if (wt > 2) { sprintf(hd, "[wait r%d st%d ready %s]", wr & 255, wr >> 8, w > 2 ? "LATE" : "ok"); stack(outT, o, hd); add(o, wt); } } }
      else if (E[i].k == 'S') { run += dt; last = E[i].t; if (f >= 0) { char o[1500]; stack(E[i].t, o, "[run]"); add(o, 1); } } }
    if (f < 0 || smp || sw) printf("%s %llu ms: run %.0f ready %.0f wait %.0f samples %d switches %d cpus", f < 0 ? "ALL" : "slow", f < 0 ? 0 : F[f].b - F[f].a, run, ready, wait, smp, sw), ({ for (int q = 0; q < 8; q++) printf(" %d", cpus[q]); puts(""); if (f >= 0) leaf(F[f].a, F[f].b); }); }
  qsort(T, nt, sizeof(T[0]), ct); for (int i = 0; i < nt && i < 26; i++) printf("%7.0f ms n %d %s\n", T[i].ms, T[i].n, T[i].s);
  }
  return 0; }
