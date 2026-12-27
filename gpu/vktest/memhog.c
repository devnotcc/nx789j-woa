// memhog <seconds> <threads>: keeps the phone's memory busy with copies and prints how much went through
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static volatile LONG64 n; static DWORD end;
static DWORD WINAPI T(void *x){ size_t s=64<<20; char *a=VirtualAlloc(0,s,MEM_COMMIT,PAGE_READWRITE),*b=VirtualAlloc(0,s,MEM_COMMIT,PAGE_READWRITE); if(!a||!b)return 1; memset(a,1,s);
  while((LONG)(GetTickCount()-end)<0){ memcpy(b,a,s); InterlockedAdd64(&n,s); char *t=a;a=b;b=t; } return 0; }
int main(int c,char **v){ int s=c>1?atoi(v[1]):10,k=c>2?atoi(v[2]):6; HANDLE h[32]; end=GetTickCount()+s*1000; for(int i=0;i<k;i++)h[i]=CreateThread(0,0,T,0,0,0);
  WaitForMultipleObjects(k,h,1,INFINITE); printf("HOG %d threads: %.1f GB/s copied\n",k,n/1e9/s); return 0; }
