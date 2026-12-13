#pragma once
#include "desk_clock.h"

namespace DeskClock {
struct Palette {uint16_t bg,ink,glow,dim,shade,fur,eye,heart,weekday,date,zone;};

// Only the sprite drawing adapter depends on M5GFX. All coordinates are native pixels.
template<class Canvas,class Text>
void render(Canvas& c,Text text,Palette p,const Reading& r,const Motion& m,uint32_t now){
  auto box=[&](int x,int y,int w,int h,uint16_t color){
    if(w>0&&h>0)c.fillRect(x,y,w,h,color);
  };
  auto heart=[&](int x,int y){
    const int rows[]={54,127,127,62,28,8};
    for(int j=0;j<6;++j)for(int i=0;i<7;++i)if(rows[j]&(1<<i))box(x+2*i-6,y+2*j,2,2,p.heart);
  };
  const char* days[]={"SUN","MON","TUE","WED","THU","FRI","SAT"};
  char buf[32];
  snprintf(buf,sizeof(buf),"%02d-%02d",r.month,r.day);
  text(days[r.weekday],10,7,p.weekday);
  text(buf,38,7,p.date);
  text(r.zone,78,7,p.zone);
  const uint32_t age=now-m.start;
  const bool hour=m.act==Act::Hour,event=hour||m.act==Act::Minute;
  const int phase=r.second>56000?r.second-60000:r.second;
  const int x=lroundf(m.x);
  const bool caught=m.act==Act::Caught,peek=caught||m.act==Act::Peek;
  const int z=caught?int(age)+2000:peek?int(age):0;
  const bool nap=m.quiet||(m.act==Act::Nap&&age<1420)||(hour&&phase>=480);
  const bool wave=m.act==Act::Wave||(event&&!hour&&phase>=480);
  const bool jump=(m.act==Act::Jump&&age<840)||(event&&phase>=-420&&phase<480)||(m.act==Act::Nap&&!nap);
  const bool walk=!nap&&!wave&&!jump&&!peek;
  const int lift=event&&abs(phase)<380?lroundf(6*cosf(phase*.00413367f)):
    m.act==Act::Jump&&age<840?lroundf(8*sinf(age*.00374f)):0;
  const uint8_t glyph[10][7]={
    {14,17,17,17,17,17,14},{4,12,4,4,4,4,14},{30,1,1,14,16,16,31},{30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2},{31,16,16,30,1,1,30},{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14},{14,17,17,15,1,1,14}};
  const int xs[]={15,64,136,185},digits[]={r.hour/10,r.hour%10,r.minute/10,r.minute%10};
  for(int i=0;i<4;++i){
    const bool up=event?(i==3||(hour&&(i>0||r.hour/10!=((r.hour+(phase<0?1:23))%24)/10))):abs(x-xs[i]-20)<=36;
    for(int row=0;row<7;++row)for(int col=0;col<5;++col)
      if(glyph[digits[i]][row]&(16>>col))box(xs[i]+8*col,25+8*row-(up?lift:0),8,8,p.ink);
  }
  for(int i=0;i<2;++i)box(116,39+i*21,8,8,m.quiet||r.second%1000<650?p.ink:p.shade);
  const int end=lroundf(Motion::marker(r.second));
  for(int i=0;i<2;++i){
    box(i?228:11,111,1,6,p.dim);
    box(i?226:12,111,2,1,p.dim);box(i?226:12,116,2,1,p.dim);
  }
  if(m.quiet)box(19,114,202,1,p.shade);
  else{
    for(int j=20;j<220;j+=4){
      if(j+3<end-4){box(j,112,3,1,p.dim);box(j,114,3,1,p.dim);}
      else if(j>end+4)box(j,114,1,1,p.shade);
    }
    box(end-4,114,9,2,r.second%1000<660?p.glow:p.dim);
  }
  const char* line="build minute";
  if(peek){
    line=caught?"caught me!":z<570?"hiding...":m.spot==0?"peek()":m.spot==1?"debugging...":"any bugs?";
    const bool side=m.spot!=0;
    const int mid=(side?53:156)+lroundf(3*sinf((z-900)*.0032f));
    int h=lroundf((side?14:16)*fmaxf(0,fminf(1,fminf((z-570)/450.f,(3740-z)/490.f))));
    if(!caught&&z>1300&&z<1750)h-=lroundf(4*sinf((z-1300)*.00698f));
    auto block=[&](int a,int b,int w,int len,uint16_t color){
      int v=h-b<len?h-b:len;
      if(v<=0)return;
      if(!side)box(mid+a,25-h+b,w,v,color);
      else if(m.spot==1)box(15-h+b,mid-a-w,v,w,color);
      else box(225+h-b-v,mid+a,v,w,color);
    };
    block(-13,0,26,19,p.fur);
    for(int i=0;i<2;++i){
      const int eye=(i?7:-10)+(caught?0:z<1550?-1:z<2450?1:0);
      bool blink=(z>1090&&z<1220)||(z>2650&&z<2810);
      block(eye,blink?7:5,3,blink||caught?1:4,p.eye);
      if(caught){block(eye,6,1,2,p.eye);block(eye+2,6,1,2,p.eye);}
      block(i?12:-16,i&&z>2000&&z<3000?6-int(3*sinf(z*.018f)):9,4,5,p.fur);
    }
    if(caught&&h>=13)heart(side?(m.spot==1?24:216):181,side?89:8);
  }else if(event){
    line=phase<0?(hour?"deploying...":"compiling..."):"build passed!";
    if(hour&&phase>=0&&phase<1500)for(int i=0;i<7;++i){
      int a=22+17*i,b=86+i%3*5+phase/150;
      box(a-2,b,5,1,p.glow);box(a,b-2,1,5,p.glow);
    }
  }else if(m.act==Act::Wave){line="hello, human!";heart(x+(x>201?-26:26),94-int(4*sinf(age*.002f)));}
  else if(m.act==Act::Dash)line="turbo mode!";
  else if(m.act==Act::Reverse)line="git revert";
  else if(m.act==Act::Jump)line="jump()";
  else if(m.act==Act::Nap)line="back online!";
  else if(m.chasing)line=m.dir>0?"syncing...":r.second<7000?"next build...":"rolling back...";
  else if(m.justLanded)line="in sync!";
  if(nap)line=m.quiet||!m.napLine?"zzz...":m.napLine;
  if(m.chasing||m.act==Act::Dash)for(int i=0;i<2;++i){
    int a=x-m.dir*(21+i*4)-2;
    if(a>=0&&a<=234)box(a,97+i*6,4+i,1,p.dim);
  }
  if(!peek||z<360||z>3980){
    const int sink=!peek?0:z<360?26*z/360:26*(4400-z)/420;
    const float step=walk?sinf(m.stride):0;
    const int floorY=112+sink-(jump?4+lift:0);
    const int bottom=floorY-(nap?1:6)-lroundf(fabsf(step));
    const int top=bottom-(nap?12:19)-lroundf(.55f*sinf((now%60000)*.003f));
    auto body=[&](int a,int b,int w,int h,uint16_t color){box(a,b,w,b+h>112?112-b:h,color);};
    const int legs[]={0,6,17,23};
    for(int i=0;i<4;++i)body(x-13+legs[i],bottom-1,3,floorY-bottom+1-lroundf(3*fmaxf(0,i%2?step:-step)),p.fur);
    body(x-13,top,26,bottom-top,p.fur);
    for(int i=0;i<2;++i){
      body(x+(i?12:-16),top+(jump||(i&&wave&&age%340<170)?-1:6),4,6,p.fur);
      int a=x+(i?7:-10)+(walk?m.dir:0);
      if(nap||now%4300<140)body(a,top+(nap?4:7),4,1,p.eye);
      else if(wave||jump){body(a,top+5,4,1,p.eye);body(a,top+6,1,2,p.eye);body(a+3,top+6,1,2,p.eye);}
      else body(a,top+5,3,3,p.eye);
    }
    if(nap&&!m.quiet)text("z z",x>202?x-37:x+18,88,p.ink);
  }
  if(!m.quiet)text(">",12,122,p.dim);
  text(line,m.quiet?12:26,122,p.glow);
  if(!m.quiet){snprintf(buf,sizeof(buf),"%02d/60",r.second/1000);text(buf,196,122,p.dim);}
}
}
