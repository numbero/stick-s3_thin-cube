#include "pet.h"
#include "companion.h"
#include "theme.h"
#include "device.h"
#include <math.h>
#include <algorithm>

namespace {
float scale=1.35f,visible=0,lift=0,meter=0,tiltX=0,tiltY=0,wakeOffset=0;
Companion::Spring gazeX,gazeY;
PetState state=PET_IDLE;
uint32_t glanceAt=0;
bool glancing=false;
uint32_t entered=0,blinkAt=0,lastDraw=0;
float clamp(float x){return std::max(0.f,std::min(1.f,x));}
float rise(float t,float a,float b){float p=clamp((t-a)/(b-a));return p*p*(3-2*p);}
float window(float t,float a,float b,float c,float d){return rise(t,a,b)*(1-rise(t,c,d));}
float bump(float t,float a,float b){return t<=a||t>=b?0:sinf((t-a)/(b-a)*M_PI);}
struct Context{float x,y,s;LGFX_Sprite* g;};
void rect(const Context& c,float x,float y,float w,float h,uint16_t color){c.g->fillRect(lroundf(c.x+x*c.s),lroundf(c.y+y*c.s),ceilf(w*c.s),ceilf(h*c.s),color);}
uint16_t starInk(float alpha){
  return rgb565(13+242*alpha,13+188*alpha,13+64*alpha);
}
void dizzyStars(const Context& c,float t){
  const float fade=1-rise(t,1650,2000);
  const float tail=std::min(1.1f,t/430);
  constexpr int segments=14;
  // Sample behind each star on the same ellipse; no frame history or allocation.
  for(int i=0;i<2;i++){
    const float angle=t/430+i*M_PI;
    for(int j=segments;j>0;j--){
      const float a=angle-tail*j/segments,b=angle-tail*(j-1)/segments;
      const float alpha=fade*(.12f+.62f*(1-float(j)/segments));
      c.g->drawLine(lroundf(c.x+(33+cosf(a)*19)*c.s),lroundf(c.y+(-8+sinf(a)*3)*c.s),
                    lroundf(c.x+(33+cosf(b)*19)*c.s),lroundf(c.y+(-8+sinf(b)*3)*c.s),starInk(alpha));
    }
  }
  // Draw both stars last so neither trail can paint over a star.
  for(int i=0;i<2;i++){
    const float angle=t/430+i*M_PI,x=33+cosf(angle)*19,y=-8+sinf(angle)*3;
    rect(c,x-2.5f,y-.5f,5,1,starInk(fade));
    rect(c,x-.5f,y-2.5f,1,5,starInk(fade));
  }
}
}
void petSetScale(float s){scale=s;}
float petHeight(){return 52*scale;}
void petSetState(PetState s){
  if(state==s)return;
  const auto now=millis();
  if(s==PET_WAKE)wakeOffset=state==PET_SLEEP?Companion::rest(petStateElapsed(now,entered)):0;
  state=s;entered=now;
}
void petTilt(float horizontal,float vertical){tiltX=horizontal;tiltY=vertical;}
PetState petState(){return state;}
void petPoke(){petSetState(PET_EXCITED);entered=millis();}
void petGlanceAtB(uint32_t ms){glanceAt=ms;glancing=true;}
void petBlinkNow(){blinkAt=millis();}
void petDraw(LGFX_Sprite* g,int y,uint32_t ms,int originX,float attention,bool speaking,float speechEntry,float soundLevel,float flinch){
  float t=petStateElapsed(ms,entered),dx=0,dy=0,eyeX=0,eyeY=0,leftEye=6.5f,rightEye=6.5f,perkL=0,perkR=0,leg=0,step=0,brow=0;
  bool asleep=state==PET_SLEEP,live=deviceStreaming(),held=deviceHeld()&&live;
  const float dt=std::min(80u,ms-lastDraw);lastDraw=ms;
  const bool home=originX<0&&g->width()==135;
  const float level=live?std::max(0.f,std::min(1.f,deviceLevel())):0;
  meter+=(level-meter)*std::min(1.f,dt/(level>meter?55.f:180.f));
  visible=clamp(visible+(live?1:-1)*dt/460.f);
  lift+=(float(held)-lift)*std::min(1.f,dt/85);
  if(visible<.01)visible=0;
  if(state==PET_IDLE){float cycle=fmodf(t,5200);dy=sinf(cycle/2600*M_PI*2)*.7;eyeX=1.3*window(cycle,900,1200,2000,2300)-1.3*window(cycle,3000,3300,4200,4600);}
  if(state==PET_CURIOUS){eyeX=2*window(t,100,320,2200,2750);dx=2*window(t,350,850,2400,3100);dy=-window(t,350,850,2400,3100);perkR=3*window(t,160,420,2200,2800);perkL=2.5*window(t,420,800,2400,3100);}
  if(state==PET_EXCITED){eyeX=1.5*window(t,40,150,280,450);leg=-1.5*bump(t,240,450)-.7*bump(t,1000,1130);dy=-4*bump(t,450,1000)-1.2*bump(t,1130,1430);step=.8*bump(t,450,1000)*sinf(t/120);perkL=perkR=3*window(t,180,450,1430,1900);}
  if(state==PET_UPSET){float v=window(t,100,280,1950,2700);eyeX=1.4*window(t,40,180,420,700);dy=-.6*v;brow=v;leftEye-=1.1*v;perkL=v;perkR=1.5*v;}
  if(state==PET_DIZZY){float decay=1-rise(t,300,1900);dx=sinf(t/140)*3*decay;dy=sinf(t/230)*.7*decay+.8*bump(t,1900,2250);leg=-.8*bump(t,1900,2250);perkL=sinf(t/210)*2*decay;perkR=-perkL;step=sinf(t/160)*decay;eyeX=1.3*window(t,2300,2500,2900,3200);if(t>2050&&t<2180)leftEye=rightEye=1.6;}
  if(state==PET_CHARGING){float c=fmodf(t,4400);dy=-.5*(bump(c,1300,1600)+bump(c,2150,2450)+bump(c,3000,3300));eyeX=1.3*window(c,180,500,3250,3800);perkL=perkR=window(c,180,500,3250,3800);}
  if(asleep){float v=Companion::rest(uint32_t(t));dy=(home?66:4)*v;leg=home?0:-3*v;perkL=perkR=-4*v;leftEye=rightEye=6.5-4.9*rise(t,400,900);}
  if(state==PET_WAKE){float v=rise(t,350,1000);dx=window(t,1900,2200,2600,3100);dy=(home?66*wakeOffset:4)*(1-v)-.8*bump(t,850,1500);leg=home?0:-3*(1-v);perkL=perkR=-4*(1-v)+2*window(t,700,1000,2500,3000);leftEye=1.6+4.9*rise(t,100,380);rightEye=1.6+4.9*rise(t,300,650);eyeX=-1.3*bump(t,1050,1550)+1.3*window(t,1650,1900,2500,2900);}
  if(live){
    // A wake transition cannot leave the radio pose with closed eyes.
    leftEye=rightEye=6.5f;leg=0;
    perkL=perkR=3;eyeX=1.2;dx=-2*lift;dy=-1.8f*meter-lift*(.6f+meter*1.5f);}
  if(!asleep&&ms-blinkAt<140)leftEye=rightEye=1.6;
  const float k=scale+(std::min(scale,1.24f)-scale)*visible;
  if(!asleep&&!live){
    if(!speaking&&(state==PET_IDLE||state==PET_CHARGING||state==PET_CURIOUS)){
      perkL+=soundLevel*.9f+flinch*1.5f;perkR+=soundLevel*2.8f+flinch*1.5f;
      dy-=soundLevel*.5f;dx-=flinch*1.8f;dy+=flinch*1.3f;
      leftEye+=soundLevel*.9f;rightEye+=soundLevel*.9f;eyeX*=1-soundLevel;
      if(flinch>.5f)leftEye=rightEye=1.6f;
    }
    eyeX+=std::max(-1.f,std::min(1.f,attention))*2;
    if(speaking){
      eyeX=0;leftEye=rightEye=8;
      perkR+=sinf(clamp(speechEntry)*M_PI)*3;
    }
  }
  if(home&&!live&&!asleep){
    const bool freeLook=state==PET_IDLE||state==PET_CHARGING;
    gazeX.update(freeLook?tiltX:0,dt*.001f);gazeY.update(freeLook?tiltY:0,dt*.001f);
    if(freeLook&&!speaking){
      dx+=4*gazeX.x;dy+=3*gazeY.x;
      eyeX=eyeX*(1-clamp(fabsf(gazeX.x)))+3*gazeX.x;
      eyeY=2*gazeY.x;
    }
    if(state==PET_CURIOUS){
      dy-=6*window(t,0,250,550,850);
      dy+=3*bump(t,850,1000)-1.5f*bump(t,1000,1200);
    }
  }
  if(live||!home||asleep){gazeX={};gazeY={};}
  if(glancing){
    const uint32_t age=ms-glanceAt;
    if(age>=850||live||asleep||originX>=0)glancing=false;
    else{
      const float glance=window(age,0,120,570,850);
      eyeX+=(3-eyeX)*glance;
      dy+=1.3f*glance;
      perkR+=3*glance;
    }
  }
  const float center=originX>=0?originX:(g->width()-66*k)/2;
  const float liveX=originX>=0?originX:16;
  Context c{center+(liveX-center)*visible+dx,float(y)+dy,k,g};
  const uint16_t skin=asleep?C::bodyDim:C::body;
  if(state==PET_CHARGING&&!live&&!home){float tick=fmodf(t,4400);for(int i=0;i<3;i++){
    float u=rise(tick,850+i*850,1450+i*850);if(tick<80+i*100||tick>1540+i*850)continue;
    rect(c,75+(58-75)*u,(28+i*7)+(24-28-i*7)*u-sinf(u*M_PI)*3,4,4,C::lite);
  }}
  const int legs[]={6,18,42,54};for(int i=0;i<4;i++)rect(c,legs[i],39,6,13+leg+(i%2?step:-step),skin);
  rect(c,0,13-perkL/2,6,13+perkL,skin);rect(c,60,13-perkR/2,6,13+perkR,skin);rect(c,6,0,54,39,skin);
  rect(c,12+eyeX,19.5-leftEye+eyeY,6,leftEye,C::eye);rect(c,48+eyeX,19.5-rightEye+eyeY,6,rightEye,C::eye);
  if(brow>.1){rect(c,11,9,4,1.6,C::brow);rect(c,15,7,4,1.6,C::brow);}
  if(state==PET_DIZZY&&t<2000&&!live)dizzyStars(c,t);
  if(!live&&state==PET_EXCITED&&t>450&&t<1700){rect(c,-5,5,1.5,5,C::lite);rect(c,-6.5,6.5,4.5,1.5,C::lite);rect(c,71,22,1.5,5,C::lite);rect(c,69.5,23.5,4.5,1.5,C::lite);}
  if(visible>.05){
    float f=held?sinf(ms/280.f)*1.6f:0;
    float rx=74-lift*2+(1-visible)*26,ry=25-lift*22-meter*5+f;
    rect(c,rx-3,ry+11+f,1.5,1.5,C::lite);rect(c,rx-5,ry+23-f,1.5,1.5,C::lite);
    rect(c,rx+11,ry-13,3,14,rgb565(181,165,140));rect(c,rx+11,ry-13,3,3,rgb565(232,210,174));
    rect(c,rx+2,ry-2,12,4,rgb565(113,99,79));rect(c,rx,ry+1,17,28,rgb565(135,117,90));
    rect(c,rx+2,ry+3,13,23,rgb565(48,42,35));rect(c,rx+4,ry+6,9,5,rgb565(166,133,67));rect(c,rx+5,ry+7,held?7:3,2,C::ink);
    for(int y:{14,17,20})rect(c,rx+4,ry+y,8,1.5,rgb565(161,138,102));
    rect(c,rx+14,ry+12,3,8,held?rgb565(61,220,151):rgb565(255,77,79));
    if(live){int marks=ceilf(meter*3);for(int i=0;i<marks;i++)rect(c,rx+3+i*4,ry-18-i*3,2,3+i*2,C::ink);}
  }
}
