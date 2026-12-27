// PC test of nxaudio/tone.inc: response per speaker, limits, heat limiter, time per 10 ms
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include "../nxaudio/tone.inc"
static double rms(int ch,double f,double a,double gain){ double s=0; int i; ToneReset(); for(i=0;i<48000;i++){ double y[2]={0,0}; y[ch]=a*sin(2*M_PI*f*i/48000); Tone(y,gain); if(i>=24000) s+=y[ch]*y[ch]; } return sqrt(s/24000)*sqrt(2)/a; }
int main(void){
  double F[]={60,100,150,200,250,300,400,500,650,800,1000,1500,2000,3000,4000,5000,6000,8000,10000,15000}; int i,k,c,bad=0;
  printf("Hz    "); for(k=0;k<20;k++) printf("%6.0f",F[k]); for(c=0;c<2;c++){ printf("\n%s",c?"bottom":"ear   "); for(k=0;k<20;k++) printf("%6.1f",20*log10(rms(c,F[k],.01,1)+1e-9)); }
  double mx=0; srand(1);
  for(int sh=0;sh<4;sh++){ double pk=0,acc=0; int n=48000*8; ToneReset(); double lp=0;
    for(i=0;i<n;i++){ double r=2.0*rand()/RAND_MAX-1,y[2]; if(sh==0) y[0]=y[1]=r; else if(sh==1) y[0]=y[1]=(i/4800)%2?0:(r>0?1:-1); else if(sh==2) y[0]=y[1]=sin(2*M_PI*300*i/48000)>0?1:-1; else { lp+=(r-lp)*.05; y[0]=y[1]=fmax(-1,fmin(1,lp*4)); }
      Tone(y,2); for(c=0;c<2;c++) if(fabs(y[c])>pk) pk=fabs(y[c]); if(i>=n-48000) acc+=y[1]*y[1]; if(y[0]!=y[0]) bad++; }
    printf("\nshape %d: peak %.3f, mean at the end %.3f (limit .333), cool %.2f",sh,pk,sqrt(acc/48000),gT.cool); if(pk>.981) bad++; }
  // bass alone: how high does it get
  for(c=0;c<2;c++){ double pk=0; ToneReset(); for(i=0;i<96000;i++){ double y[2]={0,0}; y[c]=sin(2*M_PI*300*i/48000); Tone(y,4); if(fabs(y[c])>pk) pk=fabs(y[c]); } printf("\n300 Hz at full level, %s: peak %.3f of %.2f",c?"bottom":"ear",pk,gLowMax[c]); }
  // clean: distortion of a limited tone
  { double re=0,im=0,tot=0; gHeatMax=9; ToneReset(); for(i=0;i<96000;i++){ double y[2]; y[0]=y[1]=.7*sin(2*M_PI*1000*i/48000); Tone(y,2); if(i>=48000){ re+=y[1]*cos(2*M_PI*1000*i/48000); im+=y[1]*sin(2*M_PI*1000*i/48000); tot+=y[1]*y[1]; } } double f=2*(re*re+im*im)/48000; printf("\n1 kHz limited: distortion %.3f %%, peak %.2f",100*sqrt(fabs(tot-f)/tot),sqrt(tot/24000)); gHeatMax=.333*.333; }
  clock_t t=clock(); ToneReset(); for(i=0;i<4800000;i++){ double y[2]={.3,.2}; Tone(y,2); mx+=y[0]; } printf("\n%.1f us per 10 ms on this PC (%g)\n%s\n",(clock()-t)*1e6/CLOCKS_PER_SEC/10000,mx,bad?"BAD":"ok"); return bad;
}
