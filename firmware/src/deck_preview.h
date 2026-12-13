#pragma once
#include "landscape_games.h"
#include "ui_timing.h"
#include "clawd_story_render.h"
#include <math.h>

// Draw the selector only. Never advance a paused game's clock or physics.
namespace DeckPreview {
using Scene=LandscapeGames::Scene;
constexpr int PanelX=96, PanelWidth=240-PanelX;
inline Scene choice(int i){return Scene(4-i);}
// A separate, grip-relative input for the selector. Dropped sensor readings
// and long render gaps must not reuse the previous grip.
struct Tilt {
  float x=0,y=0;
  float baseX=0,baseY=0;
  uint32_t last=0;
  bool ready=false;
  void sample(float horizontal,float pitch,uint32_t now){
    if(!isfinite(horizontal)||!isfinite(pitch)){*this=Tilt{};return;}
    const uint32_t dt=now-last;
    last=now;
    if(!ready||dt>350){
      baseX=horizontal;baseY=pitch;x=y=0;ready=true;return;
    }
    const float k=float(dt)/(75+dt);
    x+=k*(LandscapeTilt::mapped(LandscapeTilt::delta(horizontal,baseX),2,14)-x);
    y+=k*(LandscapeTilt::mapped(LandscapeTilt::delta(pitch,baseY),2,14)-y);
  }
};
struct Slide {
  static constexpr uint32_t Duration=240;
  Scene previous=Scene::None;
  uint32_t since=0;
  int direction=1;
  void start(Scene from,uint8_t rotation,uint32_t ms){
    previous=from;since=ms;direction=rotation==3?-1:1;
  }
  int offset(uint32_t ms){
    if(!LandscapeGames::valid(previous))return 0;
    const auto age=petStateElapsed(ms,since);
    if(age>=Duration){previous=Scene::None;return 0;}
    const float k=float(age)/Duration;
    return direction*int(lroundf(PanelWidth*(1-k*k*(3-2*k))));
  }
};
struct Colors {uint16_t ink,glow,dim,line,ok;};
template<class Canvas>
void star(Canvas& g,int a,int b,int h,uint16_t color){
  g.fillRect(a-h,b,2*h+1,1,color);g.fillRect(a,b-h,1,2*h+1,color);
  g.fillRect(a-1,b-1,3,3,color);
}
// Drive the pose from the demo clock, independently of the real round.
template<class Canvas>
void companion(Canvas& g,Scene scene,uint32_t tick,uint32_t ms,float gaze,float slide,bool pressed,const Tilt& tilt=Tilt{}){
  using namespace ClawdStoryRaster;
  const float t=(tick%60000)*.001f;
  const float breath=sinf((ms%2400)*Pi/1200);
  Pose a(46,103,1.16f,1);
  a.gentle=true;
  a.look=1+2*gaze;
  a.squash=1+.018f*breath;
  float jump=0;
  if(pressed){
    a.squash=.77f;a.xscale=1.08f;a.eye=2;a.left=a.right=-5;
  }else if(slide>0){
    jump=14*4*slide*(1-slide);
    a.look=3;a.right=7;a.left=4;a.eyeY=-2;
  }else if(scene==Scene::Launch){
    const float phase=fmodf(t,3.f);
    const float push=hop(phase,0,1.35f);
    jump=12*push;
    a.squash-=.22f*(hop(phase,2.35f,3)+hop(phase,1.35f,1.8f));
    a.angle=-.13f*push;a.eyeY=-3*push;a.right=10*push;a.left=4*push;
    if(push>.4f)for(int x:{18,26,66,74})g.fillRect(x,106-int(jump/2),2,2+int(push*3),Palette::lite);
  }else if(scene==Scene::Maze){
    const float lean=2*gaze-1;
    a.cx+=4*lean;a.angle=.17f*lean;a.eyeY=2;
    a.look=3*lean;a.left=6*lean;a.right=-6*lean;
    const float stride=sinf(t*10);
    for(int i=0;i<4;i++)a.steps[i]=-5*std::max(0.f,i%2?stride:-stride);
  }else if(scene==Scene::Catch){
    const float phase=fmodf(t*1.65f,1.f);
    const float reach=hop(phase,.48f,1);
    jump=8*reach;a.eyeY=-3;a.eye=8;a.left=a.right=9*reach;
    a.squash-=.14f*hop(phase,0,.42f);
    star(g,24+int(44*gaze),26+int(phase*2),3+int(2*reach),Palette::glow);
    if(reach>.45f)star(g,10,34,2,Palette::lite);
  }else{
    const float aim=gate(fmodf(t,3),.25f,.65f,1.85f,2.3f);
    a.angle=-.14f*aim;a.right=8*aim;a.eyeR=6.5f-5*aim;a.eyeY=-aim;
    if(aim>.5f){
      star(g,76,32,4,Palette::glow);
      star(g,84,40,2,Palette::lite);
    }
  }
  if(!pressed&&slide==0){
    const float lean=fabsf(tilt.x);
    a.angle=a.angle*(1-lean)+.16f*tilt.x;
    a.cx=46+(a.cx-46)*(1-lean)+3*tilt.x;
    a.look=a.look*(1-lean)+3*tilt.x;
    a.eyeY=a.eyeY*(1-fabsf(tilt.y))+3*tilt.y;
    a.right+=4*tilt.x;a.left-=4*tilt.x;
  }
  if(!pressed&&ms%3700<110)a.eye=a.eyeR=1.5f;
  a.bottom-=jump;
  const int radius=26-int(jump*.7f);
  g.fillRect(46-radius,110,2*radius,2,Dim);
  Painter<Canvas,0>(g,ClawdStory::Id::None,t).drawPet(a);
}

inline const char* hint(Scene scene){
  switch(scene){
    case Scene::Explore:return "TILT TO SCAN";
    case Scene::Catch:return "TILT TO CATCH";
    case Scene::Maze:return "TILT TO ROLL";
    case Scene::Launch:return "TILT + A TO FIRE";
    default:return "";
  }
}

// Return the horizontal position of the moving object for Clawd's gaze.
template<class Canvas,class Label>
float card(Canvas& g,Label text,Colors c,Scene scene,Scene paused,uint32_t ms,int x,const Tilt& input=Tilt{}){
  text(scene==paused?"PAUSED":hint(scene),x+100,23,scene==paused?c.ok:c.ink);
  // The maze rolls downhill. The other games use the opposite aim axis.
  const float tx=scene==paused?0:scene==Scene::Maze?input.x:-input.x;
  const float ty=scene==paused?0:input.y;
  const auto steer=[](float demo,float control){return demo*(1-fabsf(control))+control;};
  int focus=165;
  for(int a=100;a<232;a+=11)for(int b=37;b<111;b+=11)g.drawPixel(x+a,b,c.line);
  const float t=(ms%60000)*.001f;
  if(scene==Scene::Explore){
    const int a=x+165+lroundf(40*steer(cosf(t*1.6f),tx)),b=72+lroundf(20*steer(sinf(t*2),ty));
    focus=a-x;
    for(int j=0;j<3;j++)g.drawCircle(a,b,5+j*5,j?c.dim:c.ok);
    star(g,a,b,8,c.ink);star(g,x+134,52,3,c.ok);star(g,x+195,85,3,c.ok);
  }else if(scene==Scene::Catch){
    for(int j=0;j<3;j++){
      const float f=fmodf(t*.55f+j/3.f,1.f);
      star(g,x+165+lroundf(44*sinf((t+(1-f)/.55f)*2.2f)),36+lroundf(61*f),4,c.glow);
    }
    focus=165+lroundf(44*steer(sinf(t*2.2f),tx));
    g.fillRect(x+focus-13,102,27,3,c.ok);
    for(int d:{-13,11})g.fillRect(x+focus+d,98,3,4,c.ok);
  }else if(scene==Scene::Maze){
    g.drawRect(x+99,34,132,76,c.line);
    for(int j=0;j<3;j++)g.fillRect(x+130+j*32,j==1?56:35,4,53,c.dim);
    static constexpr int path[][2]={{110,47},{117,97},{147,97},{147,45},{181,45},{181,97},{216,97},{216,46}};
    const float u=fmodf(t*.92f,7.f);const int k=int(u);
    const auto coord=[&](int d){return path[k][d]+lroundf((path[k+1][d]-path[k][d])*(u-k));};
    focus=coord(0)+lroundf(4*tx);
    g.drawCircle(x+216,46,7,c.ok);g.fillCircle(x+focus,coord(1)+lroundf(3*ty),4,c.glow);
  }else if(scene==Scene::Launch){
    const float f=fmodf(t,3.f)/3;
    const float span=104-8*ty,height=45-7*tx;
    g.fillRect(x+105,96,14,5,c.dim);
    for(int i=0;i<=20;i++){
      const float u=i/20.f;
      const int a=x+112+lroundf(span*u),b=91-lroundf(height*sinf(u*3.141593f));
      g.drawPixel(a,b,c.ink);
      if(i&&i<20&&i%5==0)g.drawCircle(a,b,7,f>=u?c.ok:c.dim);
    }
    focus=112+lroundf(span*f);
    g.fillCircle(x+focus,91-lroundf(height*sinf(f*3.141593f)),4,c.glow);
  }
  return ClawdStoryRaster::clamp((focus-110)/110.f);
}
}
