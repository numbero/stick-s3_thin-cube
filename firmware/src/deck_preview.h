#pragma once
#include "landscape_games.h"
#include "ui_timing.h"
#include <math.h>

// Draw the selector only. Never advance a paused game's clock or physics.
namespace DeckPreview {
using Scene=LandscapeGames::Scene;
struct Slide {
  Scene previous=Scene::None;
  uint32_t since=0;
  int direction=1;
  void start(Scene from,uint8_t rotation,uint32_t ms){
    previous=from;since=ms;direction=rotation==3?1:-1;
  }
  int offset(uint32_t ms){
    if(!LandscapeGames::valid(previous))return 0;
    const auto age=petStateElapsed(ms,since);
    if(age>=320){previous=Scene::None;return 0;}
    const float k=age/320.f;
    return direction*int(lroundf(240*(1-k*k*(3-2*k))));
  }
};
struct Colors {uint16_t ink,glow,dim,line,ok;};
template<class Canvas,class Label>
void card(Canvas& g,Label text,Colors c,Scene scene,Scene paused,uint32_t ms,int x){
  auto star=[&](int a,int b,int h,uint16_t color){
    g.fillRect(a-h,b,2*h+1,1,color);g.fillRect(a,b-h,1,2*h+1,color);
    g.fillRect(a-1,b-1,3,3,color);
  };
  for(int i=0;i<4;i++){
    const auto id=Scene(i+1);
    const int a=x+25+i%2*36,b=44+i/2*36;
    const uint16_t color=scene==id?c.glow:c.dim;
    if(scene==id)g.drawRect(a-14,b-14,29,29,color);
    if(id==Scene::Explore){g.drawCircle(a,b,6,color);star(a,b,2,color);}
    if(id==Scene::Catch){
      star(a,b-3,4,color);g.fillRect(a-7,b+5,15,2,color);
      for(int d:{-7,6})g.fillRect(a+d,b+3,2,3,color);
    }
    if(id==Scene::Maze){
      g.drawRect(a-7,b-7,15,15,color);g.fillRect(a-3,b-7,2,10,color);
      g.fillRect(a+2,b-2,2,9,color);g.fillRect(a+4,b-5,2,2,color);
    }
    if(id==Scene::Launch){
      g.drawCircle(a+4,b-4,3,color);g.fillCircle(a-6,b+5,2,color);
      for(int j=0;j<3;j++)g.fillRect(a-6+j*3,b-j*2,2,1,color);
    }
    if(id==paused)for(int d:{6,10})g.fillRect(a+d,b+9,2,5,c.ok);
  }
  text(LandscapeGames::name(scene),x+10,102,c.glow);
  g.fillRect(x+86,25,1,86,c.line);
  text(scene==paused?"PAUSED":"PREVIEW",x+100,23,scene==paused?c.ok:c.dim);
  for(int a=100;a<232;a+=11)for(int b=37;b<111;b+=11)g.drawPixel(x+a,b,c.line);
  const float t=(ms%60000)*.001f;
  if(scene==Scene::Explore){
    const int a=x+165+lroundf(40*cosf(t*1.6f)),b=72+lroundf(20*sinf(t*2));
    for(int j=0;j<3;j++)g.drawCircle(a,b,5+j*5,j?c.dim:c.ok);
    star(a,b,8,c.ink);star(x+134,52,3,c.ok);star(x+195,85,3,c.ok);
  }else if(scene==Scene::Catch){
    for(int j=0;j<3;j++){
      const float f=fmodf(t*.55f+j/3.f,1.f);
      star(x+165+lroundf(44*sinf((t+(1-f)/.55f)*2.2f)),36+lroundf(61*f),4,c.glow);
    }
    g.fillRect(x+152+lroundf(44*sinf(t*2.2f)),102,27,3,c.ok);
  }else if(scene==Scene::Maze){
    g.drawRect(x+99,34,132,76,c.line);
    for(int j=0;j<3;j++)g.fillRect(x+130+j*32,j==1?56:35,4,53,c.dim);
    static constexpr int path[][2]={{110,47},{117,97},{147,97},{147,45},{181,45},{181,97},{216,97},{216,46}};
    const float u=fmodf(t*.92f,7.f);const int k=int(u);
    const auto coord=[&](int d){return path[k][d]+lroundf((path[k+1][d]-path[k][d])*(u-k));};
    g.drawCircle(x+216,46,7,c.ok);g.fillCircle(x+coord(0),coord(1),4,c.glow);
  }else if(scene==Scene::Launch){
    const float f=fmodf(t,3.f)/3;
    g.fillRect(x+105,96,14,5,c.dim);
    for(int i=0;i<=20;i++){
      const float u=i/20.f;
      const int a=x+112+lroundf(104*u),b=91-lroundf(47*sinf(u*3.141593f));
      g.drawPixel(a,b,c.ink);
      if(i&&i<20&&i%5==0)g.drawCircle(a,b,7,f>=u?c.ok:c.dim);
    }
    g.fillCircle(x+112+lroundf(104*f),91-lroundf(47*sinf(f*3.141593f)),4,c.glow);
  }
}
}
