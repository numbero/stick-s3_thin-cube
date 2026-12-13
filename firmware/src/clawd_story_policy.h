#pragma once
#include "ui_timing.h"
#include <stdint.h>

namespace ClawdStory {
// Append stories so the original diagnostic numbers remain compatible.
enum class Id : uint8_t { Repair, Camp, Gravity, Sticker, Hole, Space, Water, Photo, Dance, Garden, Plane, Whale, Portal, Firefly, Count, None=255 };
constexpr unsigned Count=unsigned(Id::Count);
inline bool valid(Id id){return unsigned(id)<Count;}
inline Id demoNext(Id id){return valid(id)?Id((unsigned(id)+1)%Count):Id::Repair;}
inline Id demoCommand(const char* text){
  unsigned number=0;
  if(!text||!*text)return Id::None;
  for(const char* p=text;*p;p++){
    if(*p<'0'||*p>'9')return Id::None;
    number=number*10+unsigned(*p-'0');
    if(number>Count)return Id::None;
  }
  return number?Id(number-1):Id::None;
}
inline uint32_t duration(Id id){return id==Id::Firefly?18000:id==Id::Sticker?7000:valid(id)?8000:0;}
inline bool rare(Id id){return id==Id::Gravity||id==Id::Hole||id==Id::Space||id==Id::Whale||id==Id::Portal;}
inline const char* name(Id id){
  static const char* const names[]={"repair","camp","gravity","sticker","hole","space","water","photo","dance","garden","plane","whale","portal","firefly"};
  static_assert(sizeof(names)/sizeof(*names)==Count,"Every story needs a diagnostic name");
  return valid(id)?names[uint8_t(id)]:"none";
}

enum class Trigger { Timer, Tap, Wake };
struct Surprises {
  bool tapped=false,waking=false;
  uint32_t lastTap=0,wakeAt=0;
  void wake(uint32_t now){waking=true;wakeAt=now;}
  Trigger poll(uint32_t now,bool tap,bool eligible,bool quiet,uint32_t random){
    if(tap){
      waking=false;
      const bool single=!tapped||uint32_t(now-lastTap)>=1700;
      tapped=true;lastTap=now;
      if(eligible&&single&&random%100<15)return Trigger::Tap;
    }
    if(!eligible)waking=false;
    if(waking){
      const auto age=petStateElapsed(now,wakeAt);
      if(age>=3200)waking=false;
      else if(age>=1100&&quiet){
        waking=false;
        if(random%100<5)return Trigger::Wake;
      }
    }
    return Trigger::Timer;
  }
};
struct Inputs {
  int source=0; // confirmed battery (0), external power (1), or unknown (-1)
  Trigger trigger=Trigger::Timer;
  bool sleepingHome=false,interactive=false;
  bool awake=false,home=false,takeover=true,motionHealthy=false;
  bool interrupt=false,manualInterrupt=false,manualSafe=false,charging=false;
  bool preferRepair=false,preferGravity=false;
  int battery=-1;
  uint32_t quietMs=0,stableMs=0,sleepRemainingMs=0;
};
enum class Event { None, Started, Finished, Cancelled };

// Pure timing policy. No hardware, drawing, activity timestamps or allocation.
class Policy {
 public:
  static constexpr uint32_t Minute=60000,Hour=60*Minute;
  void begin(uint32_t now,uint32_t random){
    *this=Policy();initialized=true;lastMs=now;schedule(random);
  }
  uint64_t awakeMs()const{return awake;}
  uint64_t elapsedMs()const{return clock;}
  uint64_t opportunityAt()const{return nextAt;}
  Id current()const{return active;}
  bool playing()const{return valid(active);}
  bool isDemo()const{return demo;}
  bool deskShow()const{return playing()&&!demo&&external;}
  static constexpr uint32_t RiseMs=850,SettleMs=950;
  uint32_t elapsed(uint32_t now)const{
    const auto ms=petStateElapsed(now,started);
    return !fromRest?ms:ms>RiseMs?ms-RiseMs:0;
  }
  // -1 during the clip, otherwise 1 at the resting position and 0 upright.
  float restFraction(uint32_t now)const{
    if(!fromRest)return -1;
    const auto ms=petStateElapsed(now,started);
    if(ms<RiseMs)return 1-float(ms)/RiseMs;
    if(elapsed(now)<duration(active))return -1;
    return float(elapsed(now)-duration(active))/SettleMs;
  }
  bool cooling(Id id)const{return valid(id)&&clock<coolUntil[uint8_t(id)];}

  Event update(uint32_t now,const Inputs& in,uint32_t random){
    if(!initialized)begin(now,random);
    const auto delta=petStateElapsed(now,lastMs);
    clock+=delta;
    if(wasAwake)awake+=delta;
    lastMs=now;wasAwake=in.awake;
    const bool changed=in.source>=0&&(in.source==1)!=external;
    if(changed){
      external=in.source==1;
      schedule(random);
    }
    if(in.battery>=0&&in.battery<=20)batteryPaused=true;
    else if(in.battery>=25)batteryPaused=false;
    const bool powerOK=in.source>=0&&in.battery>=0&&in.battery<=100&&(in.charging||!batteryPaused);
    const bool home=(in.awake&&in.home)||(external&&in.sleepingHome);
    const bool safe=powerOK&&in.motionHealthy&&!in.takeover;
    if(playing()){
      const bool cancel=demo?(!in.manualSafe||in.manualInterrupt||!powerOK):
        (!safe||changed||in.interrupt||!(home||(interactive&&in.interactive&&in.awake)));
      if(cancel){finish(random);return Event::Cancelled;}
      if(elapsed(now)>=duration(active)+(fromRest?SettleMs:0)){finish(random);return Event::Finished;}
      return Event::None;
    }
    if(!safe)return Event::None;
    // A user gesture already won its single probability draw. Don't roll again
    // on subsequent frames, and never let a timer steal an ordinary A press.
    if(in.trigger!=Trigger::Timer&&in.interactive&&in.awake){
      const Id id=choose(in,random,true);
      if(valid(id)&&in.sleepRemainingMs>=duration(id)+1000)return start(id,now,true);
      return Event::None;
    }
    if(!home||in.interrupt||clock<nextAt||in.quietMs<9000||in.stableMs<3000)return Event::None;
    if(!valid(candidate))candidate=choose(in,random,false);
    if(!valid(candidate)){schedule(random);return Event::None;}
    if(candidate!=Id::Firefly&&in.quietMs<12000)return Event::None;
    // Let the normal sleep transition finish before a desktop wake-up.
    if(in.awake&&in.sleepRemainingMs<duration(candidate)+1000)return Event::None;
    fromRest=external&&in.sleepingHome;
    return start(candidate,now,false);
  }
  bool startDemo(Id id,uint32_t now,const Inputs& in,uint32_t random){
    // Explicit diagnostic preview bypasses rarity/quiet windows, never voice,
    // setup, rotation, power or input ownership. It does not spend auto quota.
    if(!valid(id)||in.source<0||!in.manualSafe||in.battery<0||in.battery>100||(!in.charging&&(in.battery<=20||batteryPaused)))return false;
    if(playing())finish(random);
    active=id;started=now;demo=true;candidate=Id::None;return true;
  }
  Event cancel(uint32_t random){if(!playing())return Event::None;finish(random);return Event::Cancelled;}

 private:
  bool initialized=false,wasAwake=false,external=false,demo=false,batteryPaused=false,interactive=false,fromRest=false;
  uint32_t lastMs=0,started=0;
  uint64_t clock=0,awake=0,nextAt=0,coolUntil[Count]={};
  Id active=Id::None,previous=Id::None,candidate=Id::None;
  void schedule(uint32_t random){
    candidate=Id::None;
    nextAt=clock+(external?3*Minute+random%(5*Minute+1):10*Minute+random%(10*Minute+1));
  }
  Event start(Id id,uint32_t now,bool user){
    active=id;started=now;interactive=user;candidate=Id::None;
    return Event::Started;
  }
  void finish(uint32_t r){
    if(!demo){
      coolUntil[uint8_t(active)]=clock+(rare(active)?30:15)*Minute;
      previous=active;schedule(r);
    }
    active=Id::None;demo=interactive=fromRest=false;
  }
  Id pick(bool unusual,const Inputs& in,uint32_t random,bool ignoreCooldown=false)const{
    unsigned total=0,weights[Count]={};
    for(unsigned i=0;i<Count;i++){
      const Id id=Id(i);if(rare(id)!=unusual||id==previous||(!ignoreCooldown&&cooling(id)))continue;
      weights[i]=((id==Id::Repair&&in.preferRepair)||(id==Id::Gravity&&in.preferGravity))?2:1;
      total+=weights[i];
    }
    if(!total)return Id::None;
    unsigned ticket=random%total;
    for(unsigned i=0;i<Count;i++){if(ticket<weights[i])return Id(i);ticket-=weights[i];}
    return Id::None;
  }
  Id choose(const Inputs& in,uint32_t random,bool user)const{
    const uint32_t ticket=(random>>8)^(random*1664525u);
    if((user||external||clock>=Hour)&&random%100<10){const Id id=pick(true,in,ticket);if(valid(id))return id;}
    const Id common=pick(false,in,ticket);
    if(valid(common))return common;
    const Id uncommon=pick(true,in,ticket);
    return valid(uncommon)?uncommon:pick(false,in,ticket,true);
  }
};
}
