#include "../src/companion.h"
#include "../src/deck_preview.h"
#include "../src/firefly.h"
#include "../src/clawd_story_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>

struct DeckBounds {
  int offset;
  bool pet=false;
  void point(int x,int y){
    if(pet)assert(x>=0&&x<92&&y>=20&&y<118);
    else assert(x>=offset+DeckPreview::PanelX&&x<offset+240&&y>19&&y<118);
  }
  void drawRect(int x,int y,int w,int h,uint16_t){point(x,y);point(x+w-1,y+h-1);}
  void fillRect(int x,int y,int w,int h,uint16_t c){drawRect(x,y,w,h,c);}
  void drawCircle(int x,int y,int r,uint16_t){point(x-r,y-r);point(x+r,y+r);}
  void fillCircle(int x,int y,int r,uint16_t c){drawCircle(x,y,r,c);}
  void drawPixel(int x,int y,uint16_t){point(x,y);}
};

int main(){
  using namespace Companion;
  Events e;
  e.update(0,false,true,0,50,false);
  e.update(1,true,true,0,50,false);
  assert(e.active==Reaction::None);
  e.update(10,false,true,0,50,false);
  assert(e.active==Reaction::Search);
  e.update(210,true,true,0,50,false);
  assert(e.active==Reaction::None);
  e.update(500,false,true,0,50,false);
  e.update(6500,false,true,0,50,false);
  assert(e.active==Reaction::Search); // no simulated reconnection
  e.update(12500,false,true,0,50,false);
  assert(e.active==Reaction::None);
  e.update(14500,true,true,0,50,false);
  assert(e.active==Reaction::Welcome);
  e.update(16950,true,true,1,95,true);
  assert(e.active==Reaction::None);
  e.update(16999,true,true,1,100,true);
  assert(e.active==Reaction::None);
  e.update(17000,true,true,1,100,false);
  assert(e.active==Reaction::Full);
  e.update(17010,true,false,1,100,false);
  e.update(17020,true,true,1,100,false);
  assert(e.active==Reaction::None);
  e.update(18000,true,true,1,99,true);
  e.update(19000,true,true,1,100,false);
  assert(e.active==Reaction::None);
  e.update(0xffffff00u,false,true,0,90,false);
  e.update(250,true,true,0,90,false);
  assert(e.active==Reaction::Welcome);
  Spring spring;
  for(int i=0;i<250;i++){
    spring.update(i<50?1.f:i<100?-1.f:NAN,i%2?.033f:.2f);
    assert(fabsf(spring.x)<1.3f);
  }
  assert(fabsf(spring.x)<.001f);
  for(unsigned ms=0;ms<=1500;ms++){
    float y=77+66*rest(ms);
    const int feet=lroundf(y+39*1.55f)+int(ceilf(13*1.55f));
    assert(feet<=224);
    assert(reserveCaption(true,false,ms,false));
    if(ms<=1000)assert(reserveCaption(false,true,ms,false));
    if(ms>=1050)assert(!reserveCaption(false,true,ms,false));
    assert(!reserveCaption(false,true,ms,true));
    if(ms>=1100)assert(y>132);
  }
  using namespace ClawdStory;
  assert(demoCommand("14")==Id::Firefly);
  Inputs in;
  in.awake=in.home=in.motionHealthy=true;in.takeover=false;in.battery=85;
  in.quietMs=9000;in.stableMs=3000;in.sleepRemainingMs=21000;
  unsigned starts=0;
  for(unsigned n=0;n<256;n++){
    Policy p;p.begin(0,0);p.update(0,in,n);
    if(p.update(1200000,in,n)!=Event::Started)continue;
    assert(p.current()==Id::Firefly);
    assert(p.update(1217999,in,n)==Event::None);
    assert(p.update(1218000,in,n)==Event::Finished);
    starts++;
  }
  assert(starts>0&&starts<64);
  for(unsigned seed=0;seed<128;seed++){
    auto last=Firefly::sample(0,seed);
    for(unsigned ms=0;ms<=18000;ms+=16){
      const auto f=Firefly::sample(ms*.001f,seed);
      assert(f.x>=4&&f.x<=131&&f.y>=3&&f.y<=27);
      assert(hypotf(f.x-last.x,f.y-last.y)<5);
      assert(strlen(Firefly::words(ms))*6<=127);
      last=f;
    }
  }
  using namespace DeckPreview;
  LandscapeGames games;
  games.observe(1);
  const Colors colors{1,2,3,4,5};
  for(int i=0;i<4;i++){
    assert(choice(i)==games.selected);
    games.next(1);
  }
  for(int rotation:{1,3}){
    Slide slide;slide.start(Scene::Explore,rotation,0xffffff00u);
    const int shift=rotation==3?-PanelWidth:PanelWidth;
    assert(slide.offset(0xffffff00u)==shift);
    assert(slide.offset(0xffffff00u+Slide::Duration/2)==shift/2);
    slide.start(Scene::Maze,rotation,0xffffffc0u);
    assert(slide.previous==Scene::Maze&&slide.offset(0xffffffc0u)==shift);
    assert(slide.offset(0xffffffc0u+Slide::Duration)==0&&slide.previous==Scene::None);
    for(int ms=0;ms<60000;ms+=37)for(int id=1;id<=4;id++){
      DeckBounds bounds{ms%480-240};
      const auto paused=Scene((ms%4)+1);
      Tilt tilt;
      tilt.x=rotation==1?1:-1;
      tilt.y=ms%2?1:-1;
      const float gaze=card(bounds,[&](const char* s,int x,int y,uint16_t){
        assert(*s&&(!strcmp(s,"PAUSED"))==(Scene(id)==paused));
        bounds.drawRect(x,y,6*strlen(s),8,0);
      },colors,Scene(id),paused,ms,bounds.offset,tilt);
      if(paused==Scene(id)){
        const float frozen=card(bounds,[](const char*,int,int,uint16_t){},colors,Scene(id),paused,ms,bounds.offset);
        assert(gaze==frozen);
      }
      assert(gaze>=0&&gaze<=1);
      DeckBounds left{0,true};
      companion(left,Scene(id),ms,ms,gaze,0,false,tilt);
      companion(left,Scene(id),ms,ms,gaze,float(ms%240)/240,false);
      companion(left,Scene(id),ms,ms,gaze,0,true);
    }
  }
  puts("Companion reactions, rest, tilt, 18s firefly and four deck preview bounds passed");
}
