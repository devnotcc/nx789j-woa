// regs.exe <process>: how much memory of a program is mapped write-combined, by region size
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
int wmain(int c, wchar_t **v){ DWORD pid=0; HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0); PROCESSENTRY32W p={sizeof p}; for(BOOL k=Process32FirstW(s,&p);k;k=Process32NextW(s,&p)) if(!_wcsicmp(p.szExeFile,v[1])) pid=p.th32ProcessID;
  HANDLE h=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,0,pid); if(!h) return puts("no process"),1; MEMORY_BASIC_INFORMATION m; struct{ SIZE_T z; DWORD pr,ty; int n; } t[400]={0}; int nt=0;
  for(char *a=0;VirtualQueryEx(h,a,&m,sizeof m);a=(char*)m.BaseAddress+m.RegionSize){ if(m.State!=MEM_COMMIT||m.Type==MEM_IMAGE) continue; if(!(m.Protect&0x600)&&m.Type!=MEM_MAPPED&&!(c>2)) continue; int i; for(i=0;i<nt;i++) if(t[i].z==m.RegionSize&&t[i].pr==m.Protect&&t[i].ty==m.Type) break; if(i==nt&&nt<400) nt++; if(i<400){t[i].z=m.RegionSize;t[i].pr=m.Protect;t[i].ty=m.Type;t[i].n++;} }
  double wc=0; for(int i=0;i<nt;i++) if(t[i].pr&0x400) wc+=(double)t[i].z*t[i].n; printf("write-combined %.1f MB\n",wc/1048576); for(int i=0;i<nt;i++) if(t[i].n>=3||(t[i].pr&0x400)) printf("%5d x %6lluK protect %lx type %lx\n",t[i].n,(unsigned long long)t[i].z>>10,t[i].pr,t[i].ty); return 0; }
