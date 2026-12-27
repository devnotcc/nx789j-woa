# makes nxaudio/tone_eq.inc: the filters for the two speakers, as biquads (b0 b1 b2 a1 a2, 48 kHz)
import math,os
FS=48000
def rbj(t,f,g=0,q=0.7071):
    w=2*math.pi*f/FS; c,s=math.cos(w),math.sin(w); A=10**(g/40); a=s/(2*q)
    if t=='pk': b=(1+a*A,-2*c,1-a*A); d=(1+a/A,-2*c,1-a/A)
    elif t=='hs':
        r=2*math.sqrt(A)*a
        b=(A*((A+1)+(A-1)*c+r),-2*A*((A-1)+(A+1)*c),A*((A+1)+(A-1)*c-r)); d=((A+1)-(A-1)*c+r,2*((A-1)-(A+1)*c),(A+1)-(A-1)*c-r)
    elif t=='hp': b=((1+c)/2,-(1+c),(1+c)/2); d=(1+a,-2*c,1-a)
    elif t=='lp': b=((1-c)/2,1-c,(1-c)/2); d=(1+a,-2*c,1-a)
    return [x/d[0] for x in (*b,d[1],d[2])]
HP=[('hp',190,0,.5412),('hp',190,0,1.3066)]                     # 24 dB per octave: small speakers only move, they do not sound down there
ALL=[('pk',150,2,2),('pk',2000,2.5,1.2),('hs',6000,1.5)]
EQ=[HP+ALL+[('pk',200,-10,6.5),('pk',760,-4,3),('pk',3600,-5,3.5),('hs',4100,3),('pk',8700,3,5)],      # left: earpiece
    HP+ALL+[('pk',200,-12,5.7),('pk',800,-9,3.2),('pk',4400,-5.5,4.4),('hs',2000,1),('pk',8800,3,5)]]  # right: bottom speaker
XO=650
def row(b): return '{ '+', '.join('%.17g'%x for x in rbj(*b))+' }'
o=['// made by tune/mktone.py','#define EQ_N %d'%len(EQ[0]),'static const double kEq[2][EQ_N][5] = {']
for e in EQ: assert len(e)==len(EQ[0]); o.append('    { '+',\n      '.join(row(b) for b in e)+' },')
o+=['};','static const double kLow[5] = '+row(('lp',XO))+';','static const double kHigh[5] = '+row(('hp',XO))+';']
open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','nxaudio','tone_eq.inc'),'w',newline='\n').write('\n'.join(o)+'\n')
