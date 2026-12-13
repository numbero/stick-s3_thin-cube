#include "../src/game_pet.h"
#include "../src/deck_preview.h"
#include <cassert>
#include <cstdio>

using namespace GamePet;
struct Surface {
  Scene scene;
  int pixels=0;
  void fillRect(int x,int y,int w,int h,uint16_t){
    const bool launch=scene==Scene::Launch,wide=scene==Scene::Explore;
    assert(x>=1&&x+w<=(wide?118:72));
    assert(y>=(launch?47:38)&&y+h<=(wide?110:launch?94:101));
    pixels+=w*h;
  }
};
static LandscapeGames start(Scene scene){
  LandscapeGames g;
  g.observe(1);g.selected=scene;
  assert(g.begin(1,0,0,0));
  return g;
}
int main(){
  DeckPreview::Tilt tilt;
  tilt.sample(179,33,0xfffffff0);
  tilt.sample(-179,32,24);
  assert(tilt.x==0&&tilt.y==0);
  tilt.sample(-165,18,99);
  assert(tilt.x==.5f&&tilt.y==-.5f);
  tilt.sample(NAN,40,100);
  assert(!tilt.ready&&tilt.x==0&&tilt.y==0);
  tilt.sample(-40,30,110);tilt.sample(40,-30,610);
  assert(tilt.x==0&&tilt.y==0);
  DeckPreview::Colors colors{1,2,3,4,5};
  struct Demo {
    void drawPixel(int,int,uint16_t){}
    void drawCircle(int,int,int,uint16_t){}
    void fillCircle(int,int,int,uint16_t){}
    void fillRect(int,int,int,int,uint16_t){}
    void drawRect(int,int,int,int,uint16_t){}
  } demo;
  auto gaze=[&](Scene scene,float x,Scene paused=Scene::None){
    tilt.x=x;
    return DeckPreview::card(demo,[](const char*,int,int,uint16_t){},colors,scene,paused,620,0,tilt);
  };
  for(auto id:{Scene::Catch,Scene::Explore,Scene::Maze}){
    assert((gaze(id,1)>gaze(id,-1))==(id==Scene::Maze));
    assert(gaze(id,1,id)==gaze(id,-1,id));
  }
  State s;
  auto g=start(Scene::Maze);
  g.maze.x=100;g.maze.y=64;g.maze.vx=45;
  auto event=g.update(1,15,0,true,350);
  s.update(g,event,350);
  assert(g.maze.impact>15&&s.reaction==Mood::Bump);
  for(unsigned ms=370;ms<=2050;ms+=20){
    event=g.update(1,15,0,true,ms);s.update(g,event,ms);
    assert(g.maze.impact<15);
  }
  assert(s.reaction==Mood::Peek);
  g.maze.x=g.maze.goalX;g.maze.y=g.maze.goalY;
  event=g.update(1,0,0,true,2070);s.update(g,event,2070);
  assert(s.reaction==Mood::Cheer);
  s.update(g,{},2200);
  assert(s.ended==2070&&frame(g,s,2200).emphasis>.7f);

  s={};g=start(Scene::Launch);
  g.latchAim();
  assert(frame(g,s,350).mood==Mood::Focus);
  assert(g.fire(350));
  event=g.update(1,0,0,true,380);s.update(g,event,380);
  assert(s.reaction==Mood::Recoil);
  g.launch.finishShot();s.update(g,{},400);
  assert(s.reaction==Mood::Miss);
  g.latchAim();assert(g.fire(410));
  g.launch.x=g.launch.rings[0].x;g.launch.y=g.launch.rings[0].y;
  event=g.update(1,0,0,true,420);s.update(g,event,420);
  assert(s.reaction==Mood::Hit);
  g.pause();const auto clock=g.clock;
  s.update(g,{},12000);
  assert(g.begin(1,0,0,12050)&&g.clock==clock&&frame(g,s,12050).mood==Mood::Hit);
  g.launch.finishShot();g.latchAim();assert(g.fire(12400));
  g.launch.finishShot();g.phase=LandscapeGames::Phase::Result;
  s.update(g,{},12410);assert(s.reaction==Mood::Sigh);

  s={};g=start(Scene::Catch);
  g.catchStars.stars[0]={100,99.9f,true};
  event=g.update(1,0,0,true,330);s.update(g,event,330);
  assert(s.reaction==Mood::Miss);
  g.catchStars.stars[0]={157,99.9f,true};
  event=g.update(1,0,0,true,350);s.update(g,event,350);
  assert(s.reaction==Mood::Hit);
  g.clock+=190;
  const float one=frame(g,s,540).emphasis;
  g.catchStars.combo=4;assert(frame(g,s,540).emphasis>one);
  s={};g=start(Scene::Explore);
  g.exploration.near=true;assert(frame(g,s,350).mood==Mood::Focus);
  g.exploration.scanning=true;g.clock=550;
  assert(frame(g,s,850).emphasis==.5f);

  // Check the actual raster, including space reserved for shots, angle and combo.
  for(auto scene:{Scene::Catch,Scene::Maze,Scene::Explore,Scene::Launch}){
    g=start(scene);
    for(int sign:{-1,1})for(unsigned ms=0;ms<1700;ms+=9){
      g.clock=ms;g.offsetX=sign;g.catchStars.offset=sign;g.exploration.offset=sign;
      g.maze.vx=sign*55;g.catchStars.combo=3;g.launch.power=1;
      for(auto mood:{Mood::Track,Mood::Hit,Mood::Miss,Mood::Recoil,Mood::Bump,Mood::Peek,Mood::Cheer,Mood::Sigh}){
        if(mood==Mood::Recoil&&scene!=Scene::Launch)continue;
        if((mood==Mood::Bump||mood==Mood::Peek)&&scene!=Scene::Maze)continue;
        if((mood==Mood::Hit||mood==Mood::Miss||mood==Mood::Sigh)&&scene!=Scene::Catch&&scene!=Scene::Launch)continue;
        g.phase=(mood==Mood::Cheer||mood==Mood::Sigh)?LandscapeGames::Phase::Result:LandscapeGames::Phase::Playing;
        s={};s.reaction=mood;
        Surface surface{scene};
        draw(surface,frame(g,s,ms));
        assert(surface.pixels>500);
      }
    }
  }
  puts("Game pet: tilt, impacts, blocked movement, hit/miss, scan, resume, results and raster bounds passed");
}
