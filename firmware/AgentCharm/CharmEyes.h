#pragma once
#include <stdint.h>
#include <math.h>
// No timers, I/O, allocation or random state. Animation time belongs to the watch.
namespace CharmEyes {
enum Scene { Rest, BlinkBeat, Listen, Ponder, Speak, Grin, Doze, Soft, Inspect, Nod, Wake, Sass, Wink };
enum Tone { Plain, Glad, Kind, Intrigued };
struct Eye {
  int x,y,w,h,bend,lid,slope,glint;
  bool operator==(const Eye &b) const {
    return x==b.x && y==b.y && w==b.w && h==b.h && bend==b.bend && lid==b.lid && slope==b.slope && glint==b.glint;
  }
};
struct Pair { Eye e[2]; bool operator==(const Pair &b) const {return e[0]==b.e[0] && e[1]==b.e[1];} };
inline float ramp(int t,int a,int b){
  if(t<=a)return 0;
  if(t>=b)return 1;
  float u=float(t-a)/(b-a);return u*u*(3-2*u);
}
inline float beat(int t,int a,int b,int c,int d){return ramp(t,a,b)-ramp(t,c,d);}
inline int px(float x){return int(x+(x<0?-.5f:.5f));}
inline Pair pose(Scene s,uint32_t ms,Tone tone=Plain){
  const int t=ms<60000?int(ms):60000;
  if(s==Rest){
    int cycle=ms%47000;
    if(cycle>=9300 && cycle<11900)return pose(Sass,cycle-9300);
    if(cycle>=21900 && cycle<23100)return pose(Wink,cycle-21900);
    if(cycle>=32500 && cycle<33900)return pose(Inspect,cycle-32500);
  }
  Pair p={};
  for(int i=0;i<2;i++){
    float sign=i?1.f:-1.f, x=0,y=0,w=39,h=58,bend=0,lid=0,slope=0,close=0;
    switch(s){
      case Sass:{ // A long look, a single skeptical lid, then pure innocence.
        float lean=beat(t,60,250,1580,1830),judge=beat(t,220,530,1460,1770);
        float pop=beat(t,1760,1900,2010,2380);
        x=-38*lean; y=lean*(sign*7-7)-pop*6; w+=3*pop;
        h+=(i?-10:6)*judge+10*pop;lid=(i?54:12)*judge;
        slope=(i?-10:2)*judge; close=beat(t,1250,1640,1780,1900);break;}
      case Wink:{
        float u=beat(t,60,210,480,850);y=sign*7*u-3*u;x=10*u;
        if(i){close=u;bend=17*u;w+=7*u;}else h+=8*u;break;}
      case Inspect:case Wake:{
        float a=beat(t,40,180,350,510),b=beat(t,490,610,1000,1360);
        float u=a+b; x=25*a+36*b;y=-(sign*11+6)*u;h+=sign*14*u+6*b;w+=sign*3*u;
        close=beat(t,342,426,450,535);break;}
      case BlinkBeat:close=beat(t%740,0,86,130,280);break;
      case Rest:{
        int u=ms%8100; y=3*sinf(ms%4100*.00153248f);
        x=18*beat(u,1590,1730,2440,2750)-13*beat(u,6100,6280,6740,7140);
        close=beat(u,2960,3040,3090,3230)+beat(u,7320,7400,7440,7620);break;}
      case Listen:{
        float u=beat(t,0,170,240,460);x=-sign*(6+u*4);y=-8-5*u+2*sinf(t*.006f);
        h=68+5*u;w=41+2*u;close=beat(t%4100,3680,3740,3770,3880);break;}
      case Ponder:{
        int u=t%3900;float q=1-2*beat(u,1390,1600,3080,3330);
        x=27*q;y=-23+sign*q*8;h=51-sign*q*12;lid=(1+sign*q)*15;
        slope=sign*6;close=beat(u,1350,1450,1500,1630)+beat(u,3040,3150,3190,3310);break;}
      case Speak:{
        int u=t%2010;float a=beat(u,0,100,140,330)+.6f*beat(u,290,420,470,620)+beat(u,720,860,900,1120)+.8f*beat(u,1390,1490,1580,1820);
        y=4-11*a; h=53+11*a; w=40-3*a;close=beat(u,1160,1240,1270,1380);
        if(tone==Intrigued){x=18;h+=sign*9;y-=sign*9;}
        if(tone==Glad){float z=beat(u,680,840,1060,1210);bend=z*22;close+=z;}
        if(tone==Kind){lid=13;slope=-sign*8;y+=5;}
        break;}
      case Grin:{float u=beat(t,0,150,220,460)+.56f*beat(t,440,570,630,830);
        w=46;close=ramp(t,0,140);bend=(21+6*u)*close;y=4-15*u;break;}
      case Soft:lid=17;slope=-sign*9;close=beat(t,80,310,390,710);y=5;break;
      case Nod:{float u=beat(t,0,160,270,560);close=u;bend=10*u;y=16*u;break;}
      case Doze:close=1;bend=-10;y=16;w=39;break;
    }
    h+=( (s==Doze?5.f:bend>0?10.f:6.f)-h)*close;
    p.e[i]={px(240+sign*82+x),px(237+y),px(w),px(h),px(bend),px(lid*(1-close)),px(slope*(1-close)),s==Doze?0:1};
  }return p;
}
// Column extents for soft rectangular eyes, arched squints and slanted eyelids.
struct Column {int top,bottom,shineX;};
inline Column column(const Eye &e,int x){
  int dx=x-e.x;
  if(dx<=-e.w || dx>=e.w)return {1,0,0};
  float u=float(dx)/e.w,q=u*u;
  int mid=e.y+px(e.bend*(1.6f*q-.65f));
  int r=px(e.h*sqrtf(1-q*(.44f+.56f*q)));
  int cut=e.y-e.h+e.lid+px(e.slope*u);
  return {e.lid && cut>mid-r?cut:mid-r,mid+r,dx+13};
}
inline uint16_t color(const Eye &e,const Column &c,int y){
  if(y<c.top || y>c.bottom)return 0;
  int v=(y-e.y+e.h)*64/e.h;
  if(v<0)v=0;
  if(v>128)v=128;
  int g=53-v*20/128,b=14-v*12/128;
  if(e.h>32 && e.lid<17 && e.glint){
    int dy=y-(e.y-e.h/2);
    if(c.shineX*c.shineX+dy*dy<64)return 0xfffe;
  }
  return e.glint?uint16_t(0xf800|(g<<5)|b):uint16_t(0x8000|(21<<5)|2);
}
// Draw the union of old/new eye bounds per side. Old locations are blackened.
// Panel buffer is in wire byte order, as in playback.h with setSwapBytes(false).
struct Painter {
  Pair prev={};bool valid=false;
  template<class Panel> bool draw(Panel &panel,int origin,uint16_t *buf,const Pair &p,bool force){
    if(valid && !force && p==prev)return false;
    panel.startWrite();
    for(int i=0;i<2;i++){
      const Eye &e=p.e[i], &old=valid?prev.e[i]:e;
      if(!force && valid && e==old)continue;
      int left=e.x-e.w,right=e.x+e.w,lo=e.y-e.h-30,hi=e.y+e.h+30;
      if(old.x-old.w<left)left=old.x-old.w;
      if(old.x+old.w>right)right=old.x+old.w;
      if(old.y-old.h-30<lo)lo=old.y-old.h-30;
      if(old.y+old.h+30>hi)hi=old.y+old.h+30;
      int n=right-left+1;
      Column cols[180];
      for(int x=0;x<n;x++)cols[x]=column(e,left+x);
      for(int y=lo;y<=hi;y+=16){
        int rows=hi-y+1<16?hi-y+1:16;
        for(int j=0;j<rows;j++)for(int x=0;x<n;x++){
          uint16_t v=color(e,cols[x],y+j);buf[j*n+x]=uint16_t((v<<8)|(v>>8));
        }
        panel.pushImage(origin+left,origin+y,n,rows,buf);
      }
    }
    panel.endWrite();prev=p;valid=true;return true;
  }
};
}
