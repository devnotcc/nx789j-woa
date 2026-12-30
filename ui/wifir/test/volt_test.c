#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
typedef uint32_t ULONG; typedef unsigned char UCHAR, BOOLEAN; typedef void VOID;
#define TRUE 1
#define FALSE 0
#include "../nxpeach/peach_volt.h"
static int bad; static UCHAR b[1+16*48]; static ULONG n;
#define CK(c) do{ if(!(c)){ printf("FAIL line %d: %s\n",__LINE__,#c); bad++; } }while(0)
static void add(const char*p,ULONG wv,ULONG w,ULONG sv,ULONG s){ UCHAR*e=b+1+n*48; memset(e,0,48); strncpy((char*)e,p,32); memcpy(e+32,&wv,4); memcpy(e+36,&w,4); memcpy(e+40,&sv,4); memcpy(e+44,&s,4); b[0]=++n; }
int main(void){ VOLT_PLAN p; char t[64]; ULONG i;
 /* rounding: 950 -> 952-16+30 = 966 ; 800 asleep -> 800-16+10 = 794 */
 n=0; add("VDDD_AON_0P9",1,950,1,800); add("VDDA_RFA_0P9",1,900,0,0); add("VDDA_RFA_1P3",1,1300,1,1200); add("VDDD_WLMX_0P9",0,0,0,0);
 CK(VoltParse(b,1+n*48,&p)); CK(p.Up[0]==966&&p.Down[0]==794); CK(p.Up[3]==1314&&p.Down[3]==1194); CK(!p.Up[1]&&!p.Up[2]); CK(p.Entries==3&&!p.Unknown&&!p.Refused);
 VoltMessage(t,0,TRUE,966); CK(!strcmp(t,"{class: wlan_pdc, ss: rf, res: s5f.v, upval: 966}")); VoltMessage(t,3,FALSE,1194); CK(!strcmp(t,"{class: wlan_pdc, ss: rf, res: s7i.v, dwnval: 1194}"));
 VoltMessage(t,1,TRUE,1036); CK(!strcmp(t,"{class: wlan_pdc, ss: bb, res: s4d.v, upval: 1036}")); CK(strlen(t)<63); for(i=0;i<4;i++) CK(strlen(VoltInit[i])<63);
 /* exact limit is taken, one step above is refused, for every rail */
 { static const char*pin[4]={"VDDD_AON_0P9","VDDD_WLMX_0P9","VDDA_RFA_1P9","VDDA_RFA_1P3"}; for(i=0;i<4;i++){ ULONG m=VoltRail[i].Max, r=(m-14)&~3u; n=0; add(pin[i],1,r,0,0); CK(VoltParse(b,49,&p)&&p.Up[i]==r+14&&p.Up[i]<=m&&!p.Refused); n=0; add(pin[i],1,r+4,0,0); VoltParse(b,49,&p); CK(p.Refused==1&&!p.Up[i]); } }
 n=0; add("VDDD_AON_0P9",1,0,0,0); VoltParse(b,49,&p); CK(p.Refused==1); n=0; add("VDDD_AON_0P9",1,0xffffffff,0,0); VoltParse(b,49,&p); CK(p.Refused==1);
 n=0; add("VDDD_AON",1,900,0,0); add("VDDD_AON_0P99",1,900,0,0); VoltParse(b,97,&p); CK(p.Unknown==2&&!p.Up[0]);
 CK(!VoltParse(b,96,&p)); CK(!VoltParse(b,0,&p)); CK(!VoltParse(0,5,&p)); b[0]=17; CK(!VoltParse(b,sizeof b,&p)); b[0]=0; CK(!VoltParse(b,1,&p));
 n=0; add("VDDA_RFA_1P9xxxxxxxxxxxxxxxxxxxxxxxxxxxx",1,1900,0,0); VoltParse(b,49,&p); CK(p.Unknown==1);
 srand(1); for(i=0;i<300000;i++){ ULONG k,s=rand()%sizeof b; for(k=0;k<s;k++) b[k]=rand(); b[0]=rand()%18; VoltParse(b,(rand()&1)?1+b[0]*48u<=sizeof b?1+b[0]*48u:s:s,&p); for(k=0;k<4;k++) CK(p.Up[k]<=VoltRail[k].Max&&p.Down[k]<=VoltRail[k].Max); }
 printf(bad?"%d FAILED\n":"all right\n",bad); return bad!=0; }
