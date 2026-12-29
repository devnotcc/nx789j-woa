// 32-bit test: do memory accesses get faster in Windows' x86 translation when the file says none of them needs ordering?
#include <windows.h>
#include <stdio.h>
#ifdef META
extern const char __ImageBase;
#endif
__attribute__((section(".nxvm"),used)) DWORD meta[64]={0x18,0x80028002,0,0,0,0};
extern PVOID __safe_se_handler_table[]; extern BYTE __safe_se_handler_count;
#ifdef META
__attribute__((used)) const IMAGE_LOAD_CONFIG_DIRECTORY32 _load_config_used={ .Size=sizeof(IMAGE_LOAD_CONFIG_DIRECTORY32), .SEHandlerTable=(DWORD)__safe_se_handler_table, .SEHandlerCount=(DWORD)&__safe_se_handler_count, .VolatileMetadataPointer=(DWORD)meta };
#endif
#define N (1<<14)
__attribute__((noinline)) static void st(volatile DWORD *p, DWORD v){ for(int i=0;i<N;i+=4){ p[i]=v; p[i+1]=v+1; p[i+2]=v+2; p[i+3]=v+3; } }
__attribute__((noinline)) static DWORD ld(volatile DWORD *p){ DWORD s=0; for(int i=0;i<N;i+=4) s+=p[i]+p[i+1]+p[i+2]+p[i+3]; return s; }
__attribute__((noinline)) static DWORD mx(volatile DWORD *p, volatile DWORD *q){ DWORD s=0; for(int i=0;i<N;i+=2){ s+=q[i]; p[i]=s; p[i+1]=q[i+1]; } return s; }
static double T(void){ LARGE_INTEGER a,f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart*1e9/f.QuadPart; }
int main(void){ volatile DWORD sink=0;
  DWORD *c=VirtualAlloc(0,N*4,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE),*w=VirtualAlloc(0,N*4,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE|PAGE_WRITECOMBINE),*q=VirtualAlloc(0,N*4,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
  memset(c,1,N*4); memset(w,1,N*4); memset(q,1,N*4); SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);
  #define R(name,x) { double b=1e18; for(int r=0;r<400;r++){ double t=T(); x; t=T()-t; if(t<b)b=t; } printf("%-34s %.3f ns per access\n",name,b/N); }
  R("store, normal memory",st(c,r)) R("store, command memory (WC)",st(w,r)) R("load, normal memory",sink+=ld(c)) R("copy, normal memory",sink+=mx(c,q)) R("copy to command memory (WC)",sink+=mx(w,q)) return 0; }
