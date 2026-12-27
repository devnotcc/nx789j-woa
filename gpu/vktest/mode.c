// Screen mode. usage: mode | mode list | mode <w> <h> [hz] [fit: 0 default 1 stretch 2 center]  (as seen on the desktop, not kept over a restart)
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
int main(int c,char**v){
 DEVMODEW m={.dmSize=sizeof m}; EnumDisplaySettingsW(0,ENUM_CURRENT_SETTINGS,&m);
 printf("now %lux%lu %lu Hz direction %lu fit %lu\n",m.dmPelsWidth,m.dmPelsHeight,m.dmDisplayFrequency,m.dmDisplayOrientation,m.dmDisplayFixedOutput);
 if(c>1&&!strcmp(v[1],"list")){ DEVMODEW x={.dmSize=sizeof x}; int n=0; for(int i=0;EnumDisplaySettingsW(0,i,&x);i++){ if(x.dmBitsPerPel==32&&x.dmDisplayFixedOutput==0) printf("%lux%lu@%lu ",x.dmPelsWidth,x.dmPelsHeight,x.dmDisplayFrequency); n++; } printf("\n%d modes\n",n); }
 if(c>2){ m.dmPelsWidth=atoi(v[1]); m.dmPelsHeight=atoi(v[2]); m.dmFields=DM_PELSWIDTH|DM_PELSHEIGHT; if(c>3&&atoi(v[3])){m.dmDisplayFrequency=atoi(v[3]);m.dmFields|=DM_DISPLAYFREQUENCY;} if(c>4){m.dmDisplayFixedOutput=atoi(v[4]);m.dmFields|=DM_DISPLAYFIXEDOUTPUT;}
  LONG r=ChangeDisplaySettingsExW(0,&m,0,c>5?CDS_UPDATEREGISTRY:0,0); EnumDisplaySettingsW(0,ENUM_CURRENT_SETTINGS,&m); printf("result %ld, now %lux%lu %lu Hz fit %lu\n",r,m.dmPelsWidth,m.dmPelsHeight,m.dmDisplayFrequency,m.dmDisplayFixedOutput); if(r) return 1; }
 return 0; }
