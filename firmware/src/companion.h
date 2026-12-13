#pragma once
#include "ui_timing.h"
#include <math.h>
#include <algorithm>

namespace Companion {
enum class Reaction { None, Search, Welcome, Full };
struct Events {
  Reaction active=Reaction::None;
  bool initialized=false,online=false,missing=false,chargingBelowFull=false,celebrated=false;
  uint32_t since=0;
  uint32_t age(uint32_t now)const{return petStateElapsed(now,since);}
  void begin(Reaction next,uint32_t now){active=next;since=now;}
  void update(uint32_t now,bool linked,bool available,int power,int level,bool charging){
    if(initialized&&online&&!linked){
      missing=true;begin(Reaction::Search,now);
    }
    if(missing&&linked){
      if(active!=Reaction::Search||age(now)>=400)begin(Reaction::Welcome,now);
      else active=Reaction::None;
      missing=false;
    }
    if(power==0)chargingBelowFull=celebrated=false;
    if(power==1&&level>=0){
      if(level<100&&charging)chargingBelowFull=true;
      if(level==100&&chargingBelowFull&&!charging&&!celebrated){
        celebrated=true;
        if(active==Reaction::None)begin(Reaction::Full,now);
        chargingBelowFull=false;
      }
    }
    initialized=true;online=linked;
    if(!available||(active==Reaction::Full&&power!=1)||
       age(now)>=(active==Reaction::Search?12000u:2450u))active=Reaction::None;
  }
};
struct Spring {
  float x=0,v=0;
  void update(float target,float seconds){
    if(!isfinite(target))target=0;
    target=fmaxf(-1,fminf(1,target));
    // Small substeps keep the same damping after a slow display frame.
    for(float left=fminf(.08f,seconds);left>0;left-=.01f){
      float dt=fminf(.01f,left);
      v+=((target-x)*128-13*v)*dt;x+=v*dt;
    }
  }
};
inline float smooth(float t){t=fminf(1,fmaxf(0,t));return t*t*(3-2*t);}
inline bool reserveCaption(bool asleep,bool waking,uint32_t age,bool live){
  return !live&&(asleep||(waking&&age<1050));
}
inline float rest(uint32_t ms){return smooth(ms/1200.f);}
}
