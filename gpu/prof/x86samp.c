// x86samp.exe <process> <thread name> <samples> <out.txt>: where a 32-bit (translated) thread is, by its x86 address
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
typedef struct { DWORD a, b; wchar_t n[64]; } M; static M m[600]; static int nm; static DWORD ip[200000]; static int n, bad;
static int cmp(const void*a,const void*b){ DWORD x=*(DWORD*)a,y=*(DWORD*)b; return x<y?-1:x>y; }
int wmain(int c, wchar_t **v){ if(c<5) return 1; DWORD pid=0,tid=0; int want=_wtoi(v[3]); FILE *o=_wfopen(v[4],L"w");
  HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0); PROCESSENTRY32W p={sizeof p}; for(BOOL k=Process32FirstW(s,&p);k;k=Process32NextW(s,&p)) if(!_wcsicmp(p.szExeFile,v[1])) pid=p.th32ProcessID;
  if(!pid){ fprintf(o,"no process\n"); return 2; }
  s=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid); MODULEENTRY32W e={sizeof e}; for(BOOL k=Module32FirstW(s,&e);k&&nm<600;k=Module32NextW(s,&e)) if((ULONG64)e.modBaseAddr<0x100000000ull){ m[nm].a=(DWORD)(ULONG64)e.modBaseAddr; m[nm].b=m[nm].a+e.modBaseSize; wcsncpy(m[nm++].n,e.szModule,63); }
  s=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0); THREADENTRY32 t={sizeof t}; for(BOOL k=Thread32First(s,&t);k;k=Thread32Next(s,&t)) if(t.th32OwnerProcessID==pid){ HANDLE h=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,0,t.th32ThreadID); PWSTR d=0; if(h){ GetThreadDescription(h,&d); if(d&&!wcscmp(d,v[2])) tid=t.th32ThreadID; CloseHandle(h);} }
  if(!tid) tid=_wtoi(v[2]);
  HANDLE h=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,0,tid); if(!h){ fprintf(o,"thread %u error %u\n",tid,GetLastError()); return 3; }
  timeBeginPeriod(1);
  for(int i=0;i<want;i++){ if(Wow64SuspendThread(h)==(DWORD)-1){ bad++; break; } WOW64_CONTEXT x={0}; x.ContextFlags=WOW64_CONTEXT_CONTROL; if(Wow64GetThreadContext(h,&x)) ip[n++]=x.Eip; else bad++; ResumeThread(h); Sleep(1+(i%3)); }
  qsort(ip,n,4,cmp); fprintf(o,"samples %d bad %d thread %u\n",n,bad,tid);
  for(int i=0;i<n;){ int j=i; while(j<n&&ip[j]==ip[i]) j++; int k; for(k=0;k<nm;k++) if(ip[i]>=m[k].a&&ip[i]<m[k].b) break; fprintf(o,"%d %ls %x\n",j-i,k<nm?m[k].n:L"?",k<nm?ip[i]-m[k].a:ip[i]); i=j; }
  fclose(o); return 0; }
