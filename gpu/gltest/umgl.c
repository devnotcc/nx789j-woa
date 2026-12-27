// what Windows answers when opengl32.dll asks for this adapter's OpenGL driver
#include <windows.h>
#include <stdio.h>
typedef struct{HDC hDc;UINT hAdapter;LUID l;UINT src;}O; typedef struct{UINT hAdapter;int type;void*p;UINT n;}Q;
struct{WCHAR name[MAX_PATH];ULONG ver,flags;}g;
int main(){ HMODULE m=LoadLibraryA("gdi32.dll"); LONG(WINAPI*op)(O*)=(void*)GetProcAddress(m,"D3DKMTOpenAdapterFromHdc"),(WINAPI*qu)(Q*)=(void*)GetProcAddress(m,"D3DKMTQueryAdapterInfo"); O o={GetDC(0)}; printf("open %lx\n",op(&o)); Q q={o.hAdapter,2,&g,sizeof g}; LONG r=qu(&q); printf("query %lx name '%ls' ver %lu flags %lx\n",r,g.name,g.ver,g.flags); }
