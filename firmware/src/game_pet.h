#pragma once
#include "landscape_games.h"
#include "clawd_story_render.h"

// Visual reactions use the round clock so pausing also freezes a gesture.
// Only the short end-of-round flourish continues on wall time.
namespace GamePet {
using Scene=LandscapeGames::Scene;
using ClawdStoryRaster::Pose;
enum class Mood { Track, Focus, Recoil, Hit, Miss, Bump, Peek, Cheer, Sigh };

struct State {
  Mood reaction=Mood::Track;
  uint32_t since=0,lastMove=0,ended=0;
  bool flying=false;

  void update(const LandscapeGames& game,const LandscapeGames::Events& events,uint32_t ms){
    if(game.result()){
      if(reaction!=Mood::Cheer&&reaction!=Mood::Sigh){
        const bool sad=(game.playing==Scene::Launch&&!game.launch.won)||
                       (game.playing==Scene::Catch&&!game.catchStars.score);
        reaction=sad?Mood::Sigh:Mood::Cheer;
        ended=ms;
      }
      return;
    }
    if(!game.active()||!game.ready(ms))return;
    const uint32_t now=game.clock;
    auto show=[&](Mood mood){reaction=mood;since=now;};
    if(game.playing==Scene::Maze){
      const auto& m=game.maze;
      if(hypotf(m.vx,m.vy)>4||hypotf(game.offsetX,game.offsetY)<.28f)lastMove=now;
      if(m.impact>15&&(reaction!=Mood::Bump||now-since>340))show(Mood::Bump);
      else if(now-lastMove>1600){show(Mood::Peek);lastMove=now;}
    }else if(game.playing==Scene::Launch){
      const bool inFlight=game.launch.phase==TelekineticLaunch::Phase::Flight;
      if(events.launch.hits)show(Mood::Hit);
      else if(!flying&&inFlight)show(Mood::Recoil);
      else if(flying&&!inFlight&&!game.launch.shotHits)show(Mood::Miss);
      flying=inFlight;
    }else if(events.catchStars.caught||events.catchStars.missed){
      show(game.catchStars.feedback==StarCatch::Feedback::Caught?Mood::Hit:Mood::Miss);
    }
  }
};

struct Frame {
  Pose body;
  Mood mood=Mood::Track;
  float emphasis=0;
  Frame(float cx,float bottom,float size):body(cx,bottom,size,1){body.gentle=true;}
};

inline Frame frame(const LandscapeGames& game,const State& state,uint32_t ms){
  using ClawdStoryRaster::clamp;
  using ClawdStoryRaster::gate;
  using ClawdStoryRaster::hop;
  using ClawdStoryRaster::rise;
  using ClawdStoryRaster::Pi;
  const Scene scene=game.playing;
  const bool wide=scene==Scene::Explore,launch=scene==Scene::Launch;
  // Leave the launch shot counter above and angle/power below the sprite.
  Frame f(wide?59:36,wide?105:launch?91:94,wide?1.05f:launch?.66f:.81f);
  Pose& a=f.body;
  const float t=(game.clock%60000)*.001f;
  const float age=(game.result()?petStateElapsed(ms,state.ended):game.clock-state.since)*.001f;
  a.squash=1+.022f*sinf((ms%2200)*Pi/1100);
  a.look=2;
  if(game.result()){
    f.mood=state.reaction;
  }else if(wide){
    const auto& e=game.exploration;
    a.look=3*e.offset;a.eyeY=3*e.offsetY;a.angle=.11f*e.offset;
    a.cx+=6*e.offset;
    if(e.near||e.scanning){
      f.mood=Mood::Focus;
      f.emphasis=e.scanning?e.progress(game.clock):0;
      a.eyeR=1.3f;a.eye=8;a.right=7;a.squash=.93f;
      a.angle=-.09f;a.cx+=4;
    }
  }else if(scene==Scene::Catch){
    const auto& c=game.catchStars;
    a.cx+=4*c.offset;a.angle=.1f*c.offset;
    float lowest=0;
    for(const auto& star:c.stars)if(star.active&&star.y>lowest){
      lowest=star.y;
      a.look=3*(star.x-StarCatch::CenterX)/StarCatch::SpanX;
      a.eyeY=(star.y-70)*.1f;
      a.left=a.right=5*clamp((star.y-74)/26);
    }
  }else if(scene==Scene::Maze){
    a.look=(game.maze.x-153)/25;a.eyeY=(game.maze.y-73)/15;
    a.angle=.18f*game.offsetX;a.cx+=3*game.offsetX;
    a.left=5*game.offsetX;a.right=-a.left;
    const float stride=sinf(t*12)*clamp(hypotf(game.maze.vx,game.maze.vy)/32);
    for(int i=0;i<4;i++)a.steps[i]=-5*std::max(0.f,i%2?stride:-stride);
  }else if(launch){
    const auto& g=game.launch;
    if(g.phase==TelekineticLaunch::Phase::Aim){
      a.squash=1-.14f*g.power;a.eyeY=g.angle/27;a.right=6*g.power;
      a.eyeR=2;a.angle=.08f;
      if(game.shotLatched){f.mood=Mood::Focus;a.eye=2;a.squash=.72f;a.left=-5;}
    }else{
      a.look=(g.x-155)/24;a.eyeY=(g.y-75)/13;
      for(const auto& ring:g.rings)if(!ring.lit&&hypotf(g.x-ring.x,g.y-ring.y)<25){
        a.eye=9;a.left=a.right=7;a.squash=1.06f;
      }
    }
  }
  if(!game.result()&&f.mood==Mood::Track&&age<.78f)f.mood=state.reaction;
  switch(f.mood){
    case Mood::Hit:
    case Mood::Cheer:{
      const bool win=f.mood==Mood::Cheer;
      const unsigned streak=launch?game.launch.shotHits:game.catchStars.combo;
      const float power=win?1:.54f+.15f*std::min(streak,3u);
      const float jump=power*(hop(age,0,.38f)+(win?.75f:streak>=3?.5f:0)*hop(age,.42f,.74f));
      f.emphasis=jump;
      a.bottom-=(wide?8:launch?5:9)*jump;
      a.left=a.right=9*jump;a.eyeR=-1;a.eye=jump>.35f?1.8f:7;
      a.angle=-.13f*jump;a.eyeY=-2*jump;a.squash-=.1f*hop(age,.35f,.46f);
      break;
    }
    case Mood::Miss:
    case Mood::Sigh:{
      const float droop=gate(age,0,.17f,.48f,f.mood==Mood::Sigh?1.6f:.78f);
      a.squash=1-.23f*droop;a.eyeY=4*droop;a.eyeR=-1;a.eye=6.5f-4*droop;
      a.left=a.right=-6*droop;a.angle=.1f*droop;f.emphasis=droop;
      break;
    }
    case Mood::Recoil:{
      const float kick=hop(age,0,.3f);
      a.bottom-=3*kick;a.cx-=7*kick;a.angle=-.24f*kick;a.left=a.right=7*kick;
      a.eye=6.5f-5*kick;
      break;
    }
    case Mood::Bump:{
      const float shock=1-rise(age,.04f,.34f);
      a.cx+=4*shock*sinf(age*57);a.eye=6.5f-5*shock;a.squash-=.16f*shock;
      f.emphasis=shock;
      break;
    }
    case Mood::Peek:{
      const float peek=gate(age,0,.22f,.54f,.78f);
      a.cx+=4*peek;a.angle-=.17f*peek;a.eyeR=6.5f-5*peek;a.right+=6*peek;
      break;
    }
    default:break;
  }
  if(ms%3500<90&&f.mood!=Mood::Focus)a.eye=a.eyeR=1.5f;
  return f;
}

template<class Canvas>
void draw(Canvas& g,const Frame& f){
  using namespace ClawdStoryRaster;
  const auto& a=f.body;
  Painter<Canvas,0>(g,ClawdStory::Id::None,0).drawPet(a);
  if(f.emphasis<.25f)return;
  const int x=lroundf(a.cx),y=lroundf(a.bottom-48*a.k);
  if(f.mood==Mood::Hit||f.mood==Mood::Cheer){
    for(int side:{-1,1}){
      const int px=x+side*int(36*a.k),py=y+(side<0?6:0);
      g.fillRect(px-2,py,5,1,Palette::glow);g.fillRect(px,py-2,1,5,Palette::glow);
    }
  }else if(f.mood==Mood::Focus){
    for(int i=0;i<3;i++)if(f.emphasis*3>i)g.fillRect(x+34+i*4,y+6-i*3,2,4,Palette::ok);
  }else if(f.mood==Mood::Bump){
    g.fillRect(5,50,2,5,Palette::lite);g.fillRect(9,48,2,4,Palette::lite);
  }else if(f.mood==Mood::Miss||f.mood==Mood::Sigh){
    g.fillRect(62,y+7,2,4,Blue);g.fillRect(61,y+10,4,2,Blue);
  }
}
}
