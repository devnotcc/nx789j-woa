// nxprof.exe <process name> <seconds> <out.txt>: CPU samples, context switches and system calls of one process (ETW kernel logger)
#define INITGUID
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
DEFINE_GUID(gPerf, 0xce1dbfb4,0x137e,0x4da6,0x87,0xb0,0x3f,0x59,0xaa,0x10,0x2c,0xbc);
DEFINE_GUID(gImg,  0x2cb15d1d,0x5fc1,0x11d2,0xab,0xe1,0x00,0xa0,0xc9,0x11,0xf5,0x18);
DEFINE_GUID(gThr,  0x3d6fa8d1,0xfe05,0x11d0,0x9d,0xda,0x00,0xc0,0x4f,0xd7,0xba,0x7c);
static DWORD pid; static wchar_t name[64];
#define NT 65536
static unsigned char mine[NT*4];                     // by thread id
typedef struct { ULONG64 b, s; wchar_t n[80]; } Img; static Img im[4000]; static int nim;
typedef struct { ULONG64 k; DWORD tid; DWORD n; } Hit; 
#define HS (1<<20)
static Hit smp[HS], sys_[HS]; static ULONG64 nsmp, nall, nsys, ncs; static DWORD cur[64]; static DWORD cs[NT*4], sc[NT*4], sk[NT*4], su[NT*4];
static ULONG64 t0, t1;
static void add(Hit *h, ULONG64 k, DWORD tid){ DWORD i=(DWORD)((k*0x9E3779B97F4A7C15ull)>>44) ^ (tid*2654435761u>>12); for(;;i++){ i&=HS-1; if(!h[i].n){h[i].k=k;h[i].tid=tid;h[i].n=1;return;} if(h[i].k==k&&h[i].tid==tid){h[i].n++;return;} } }
static int pass;
static void WINAPI ev(EVENT_RECORD *e){
  const GUID *g=&e->EventHeader.ProviderId; UCHAR op=e->EventHeader.EventDescriptor.Opcode; UCHAR *d=e->UserData; USHORT l=e->UserDataLength; DWORD cpu=GetEventProcessorIndex(e)&63;
  if(IsEqualGUID(g,&gImg)&&(op==10||op==3||op==4)&&pass==0){ if(l<60) return; DWORD p=*(DWORD*)(d+16); if(p!=pid&&p!=0&&p!=4) return;
    Img *x=im; int i; for(i=0;i<nim;i++) if(im[i].b==*(ULONG64*)d) return; if(nim>=4000) return; x=im+nim++; x->b=*(ULONG64*)d; x->s=*(ULONG64*)(d+8);
    wchar_t *f=(wchar_t*)(d+56), *q=wcsrchr(f,L'\\'); wcsncpy(x->n,q?q+1:f,79); return; }
  if(pass==0) return;
  if(IsEqualGUID(g,&gThr)&&op==36){ DWORD nt=*(DWORD*)d; cur[cpu]=nt; if(nt<NT*4&&mine[nt]){ cs[nt]++; ncs++; } return; }
  if(!IsEqualGUID(g,&gPerf)) return;
  if(op==46){ ULONG64 ip=*(ULONG64*)d; DWORD t=*(DWORD*)(d+8); nall++; if(t<NT*4&&mine[t]){ nsmp++; add(smp,ip,t); if(ip>>63) sk[t]++; else su[t]++; } }
  else if(op==51){ DWORD t=cur[cpu]; if(t<NT*4&&mine[t]){ nsys++; sc[t]++; add(sys_,*(ULONG64*)d,t); } }
}
static int byn(const void*a,const void*b){ DWORD x=((Hit*)a)->n,y=((Hit*)b)->n; return x<y?1:x>y?-1:0; }
static void nm(ULONG64 a, wchar_t *o){ for(int i=0;i<nim;i++) if(a>=im[i].b&&a<im[i].b+im[i].s){ swprintf(o,120,L"%ls+0x%llx",im[i].n,a-im[i].b); return; } swprintf(o,120,L"?0x%llx",a); }
static wchar_t *tn(DWORD t){ static wchar_t b[8][40]; static int k; k=(k+1)&7; b[k][0]=0; HANDLE h=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,0,t); PWSTR s=0; if(h){ GetThreadDescription(h,&s); if(s){ wcsncpy(b[k],s,39); LocalFree(s);} CloseHandle(h);} return b[k]; }
int wmain(int c, wchar_t **v){
  if(c<4) return 1; wcsncpy(name,v[1],63); int sec=_wtoi(v[2]); FILE *o=_wfopen(v[3],L"w, ccs=UTF-8"); if(!o) return 2;
  HANDLE sn=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS|TH32CS_SNAPTHREAD,0); PROCESSENTRY32W pe={sizeof pe}; for(BOOL k=Process32FirstW(sn,&pe);k;k=Process32NextW(sn,&pe)) if(!_wcsicmp(pe.szExeFile,name)) pid=pe.th32ProcessID;
  if(!pid){ fwprintf(o,L"no process\n"); return 3; } 
  HANDLE tk; TOKEN_PRIVILEGES tp={1}; OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES,&tk); LookupPrivilegeValueW(0,L"SeSystemProfilePrivilege",&tp.Privileges[0].Luid); tp.Privileges[0].Attributes=2; AdjustTokenPrivileges(tk,0,&tp,0,0,0);
  static struct { EVENT_TRACE_PROPERTIES p; wchar_t n[64]; wchar_t f[260]; } P; wchar_t etl[]=L"C:\\peach-stage1\\t\\nxprof.etl"; DeleteFileW(etl);
  #define INIT memset(&P,0,sizeof P); P.p.Wnode.BufferSize=sizeof P; P.p.LoggerNameOffset=offsetof(__typeof__(P),n); P.p.LogFileNameOffset=offsetof(__typeof__(P),f); wcscpy(P.f,etl);
  INIT; ControlTraceW(0,KERNEL_LOGGER_NAMEW,&P.p,EVENT_TRACE_CONTROL_STOP);
  INIT; P.p.Wnode.Guid=SystemTraceControlGuid; P.p.Wnode.Flags=WNODE_FLAG_TRACED_GUID; P.p.Wnode.ClientContext=1; P.p.BufferSize=1024; P.p.MinimumBuffers=32; P.p.MaximumBuffers=128; P.p.LogFileMode=EVENT_TRACE_FILE_MODE_SEQUENTIAL;
  P.p.EnableFlags=EVENT_TRACE_FLAG_PROCESS|EVENT_TRACE_FLAG_THREAD|EVENT_TRACE_FLAG_IMAGE_LOAD|EVENT_TRACE_FLAG_PROFILE|EVENT_TRACE_FLAG_CSWITCH|EVENT_TRACE_FLAG_SYSTEMCALL;
  TRACEHANDLE h; ULONG r=StartTraceW(&h,KERNEL_LOGGER_NAMEW,&P.p); if(r){ fwprintf(o,L"start %u\n",r); return 4; }
  LARGE_INTEGER a,b,f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); Sleep(sec*1000); QueryPerformanceCounter(&b);
  INIT; ControlTraceW(h,0,&P.p,EVENT_TRACE_CONTROL_STOP); fwprintf(o,L"lost events %u buffers %u\n",P.p.EventsLost,P.p.LogBuffersLost);
  THREADENTRY32 te={sizeof te}; sn=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0); for(BOOL k=Thread32First(sn,&te);k;k=Thread32Next(sn,&te)) if(te.th32OwnerProcessID==pid&&te.th32ThreadID<NT*4) mine[te.th32ThreadID]=1;
  for(pass=0;pass<2;pass++){ EVENT_TRACE_LOGFILEW L={0}; L.LogFileName=etl; L.ProcessTraceMode=PROCESS_TRACE_MODE_EVENT_RECORD; L.EventRecordCallback=ev; TRACEHANDLE t=OpenTraceW(&L); if(t==INVALID_PROCESSTRACE_HANDLE){ fwprintf(o,L"open %u\n",GetLastError()); return 5; } ProcessTrace(&t,1,0,0); CloseTrace(t); }
  double s=(double)(b.QuadPart-a.QuadPart)/f.QuadPart; fwprintf(o,L"%.1f s, samples %llu of %llu, per s: switches %.0f, system calls %.0f, images %d\n",s,nsmp,nall,ncs/s,nsys/s,nim);
  double per=nall/s/8/100; // samples per second and core -> percent
  for(int k=0;k<18;k++){ DWORD best=0; for(DWORD i=1;i<NT*4;i++) if(sk[i]+su[i]>sk[best]+su[best]) best=i; if(!(sk[best]+su[best])) break; fwprintf(o,L"T %6u %-26ls user %5.1f kernel %5.1f %% switches/s %6.0f calls/s %7.0f\n",best,tn(best),su[best]/s/per,sk[best]/s/per,cs[best]/s,sc[best]/s); sk[best]=su[best]=0; }
  wchar_t w[128];
  static Hit x[HS]; int n;                          // system calls, all threads together, then per thread
  for(int per_t=0;per_t<2;per_t++){ memset(x,0,sizeof x); for(int i=0;i<HS;i++) if(sys_[i].n){ DWORD t=per_t?sys_[i].tid:0; for(DWORD q=0;q<sys_[i].n;q++) add(x,sys_[i].k,t); } qsort(x,HS,sizeof(Hit),byn); fwprintf(o,L"-- system calls %ls\n",per_t?L"by thread":L"together"); for(n=0;n<(per_t?36:26)&&x[n].n;n++){ nm(x[n].k,w); fwprintf(o,L"C %7.0f/s %6u %-22ls %ls\n",x[n].n/s,x[n].tid,per_t?tn(x[n].tid):L"",w); } }
  // samples by module, by thread+module, raw kernel addresses grouped by 64 bytes
  memset(x,0,sizeof x); for(int i=0;i<HS;i++) if(smp[i].n){ int m; for(m=0;m<nim;m++) if(smp[i].k>=im[m].b&&smp[i].k<im[m].b+im[m].s) break; for(DWORD q=0;q<smp[i].n;q++) add(x,m<nim?im[m].b:0,0); } qsort(x,HS,sizeof(Hit),byn); fwprintf(o,L"-- modules\n"); for(n=0;n<24&&x[n].n;n++){ nm(x[n].k,w); fwprintf(o,L"M %5.1f %% %ls\n",x[n].n/s/per,w); }
  memset(x,0,sizeof x); for(int i=0;i<HS;i++) if(smp[i].n&&(smp[i].k>>63)) for(DWORD q=0;q<smp[i].n;q++) add(x,smp[i].k&~63ull,0); qsort(x,HS,sizeof(Hit),byn); fwprintf(o,L"-- kernel addresses\n"); for(n=0;n<300&&x[n].n>1;n++){ nm(x[n].k,w); fwprintf(o,L"K %6u %ls\n",x[n].n,w); }
  memset(x,0,sizeof x); for(int i=0;i<HS;i++) if(smp[i].n&&!(smp[i].k>>63)) for(DWORD q=0;q<smp[i].n;q++) add(x,smp[i].k&~255ull,smp[i].tid); qsort(x,HS,sizeof(Hit),byn); fwprintf(o,L"-- program addresses\n"); for(n=0;n<120&&x[n].n>1;n++){ nm(x[n].k,w); fwprintf(o,L"U %6u %-20ls %ls\n",x[n].n,tn(x[n].tid),w); }
  fclose(o); DeleteFileW(etl); return 0; }
