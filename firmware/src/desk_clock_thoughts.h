#pragma once
#include <stdint.h>

namespace DeskClock {
enum class Topic : uint8_t {Wave,Reverse,Dash,Jump,Peek,Minute,Hour,Stroll,Count};
struct Pair {const char *first,*second;};

// Two exchanges per voice keep the weighting independent of the repeat guard.
inline const Pair& exchange(Topic topic,unsigned index){
  static const Pair bank[][6]={
    {{"ping?","pong!"},{"hello, human!","connection stable."},
     {"just stretching","ok. missed you."},{"not waving.","airing my paws."},
     {"saved you a seat","right beside me"},{"hey, you!","glad you're here."}},
    {{"undo last step","undo the undo"},{"git revert","back to the future."},
     {"not lost.","just moonwalking"},{"wrong way?","i meant to do that."},
     {"forgot something","oh. it's you!"},{"one step back","two for us."}},
    {{"skipping frames","too many frames"},{"turbo mode!","fan not included."},
     {"i know a shortcut","wrong shortcut."},{"easy pace.","why am i panting?"},
     {"race you there!","you win this one"},{"follow me!","i'll wait here."}},
    {{"testing gravity","still works."},{"jump()","returned to earth."},
     {"i can fly!","briefly."},{"watch this!","nailed the landing."},
     {"a star for you!","got a digit!"},{"high five?","a little higher!"}},
    {{"checking for bugs","found a human!"},{"debugging...","you found me first!"},
     {"you can't see me","you saw nothing"},{"perfect disguise.","how did you know?"},
     {"still there?","there you are!"},{"anyone home?","oh hi, neighbor!"}},
    {{"one last test","green on my end"},{"compiling...","build passed!"},
     {"easy. watch this","nobody saw that"},{"who needs a clock?","oh. right. me."},
     {"a fresh minute","all yours!"},{"one more minute?","here you go."}},
    {{"deploying time","shipped!"},{"hour update...","no bugs. i hope."},
     {"i lift digits","heavy zeros!"},{"just two zeros","why so heavy?"},
     {"a whole new hour","take it easy"},{"new hour ahead","let's share it."}},
    {{"counting ticks","no drift today"},{"clock patrol","all ticks present."},
     {"tiny legs","perfect timing"},{"not in a hurry","time can wait."},
     {"one step at a time","no rush"},{"walking with you","my favorite part."}}
  };
  static_assert(sizeof(bank)/sizeof(bank[0])==unsigned(Topic::Count),"missing clock lines");
  return bank[unsigned(topic)][index];
}

struct Thoughts {
  uint8_t previous[unsigned(Topic::Count)]={};
  Pair pair={"build minute","in sync!"};
  const char *ambient=nullptr,*powerNote=nullptr,*tapNote=nullptr,*tail=nullptr;
  uint32_t shownAt=0,powerAt=0,tapAt=0,idleAt=0,walkAt=0,tailAt=0,walkDelay=0;
  uint32_t lastTap=0,lastBurst=0;
  int source=-1,level=-1;
  char key=0;
  uint8_t streak=0;
  bool burst=false,strolling=false,fullSeen=false;
  int32_t seen[5]={};

  void pick(Topic topic,uint32_t seed){
    const unsigned roll=(seed>>8)%100;
    unsigned index=(roll<45?0:roll<75?2:4)+(seed>>31);
    auto& last=previous[unsigned(topic)];
    if(last==index+1)index^=1;
    last=index+1;
    pair=exchange(topic,index);
  }
  void reset(uint32_t now,uint32_t seed){
    ambient=powerNote=tapNote=tail=nullptr;
    idleAt=walkAt=now;walkDelay=18000+seed%22001;
    source=level=-1;fullSeen=strolling=false;key=0;streak=0;
  }
  void press(uint32_t now,char k){
    ambient=tail=nullptr;strolling=false;idleAt=walkAt=now;
    if(k=='Q'){tapNote=powerNote=nullptr;streak=0;key=0;return;}
    streak=(key==k&&now-lastTap<=900)?streak+1:1;
    key=k;lastTap=now;
    if(streak>=3){
      streak=0;
      if(!burst||now-lastBurst>=15000){
        tapNote=k=='A'?"am i a keyboard?":"tiny legs! please!";
        tapAt=lastBurst=now;burst=true;
      }
    }
  }
  void power(uint32_t now,int input,int battery){
    if(input<0)return;
    if(input==0){powerNote=nullptr;fullSeen=false;}
    else if(level>=0&&level<100&&battery==100&&!fullSeen){
      powerNote="fully caffeinated";powerAt=now;fullSeen=true;
    }else if(source==0){powerNote="unlimited power!";powerAt=now;}
    source=input;
    if(battery>=0)level=battery;
  }
  template<class Time>
  const char* calendar(const Time& r){
    int i=-1;
    if(!r.hour&&!r.minute)i=0;
    else if(r.hour==11&&r.minute==11)i=1;
    else if(r.hour<5)i=2;
    else if(r.weekday==1&&r.hour>=7&&r.hour<11)i=3;
    else if(r.weekday==5&&r.hour>=17&&r.hour<20)i=4;
    if(i<0||seen[i]==r.dateKey)return nullptr;
    static const char* const lines[]={"new day. new bugs.","make a wish!","you too?","booting monday...","deploy? on friday?"};
    seen[i]=r.dateKey;
    return lines[i];
  }
  template<class Time>
  void walk(uint32_t now,const Time& r,uint32_t seed,bool settled){
    if(tail&&now-tailAt>=1250)tail=nullptr;
    if(tapNote&&now-tapAt>10000)tapNote=nullptr;
    if(powerNote&&now-powerAt>18000)powerNote=nullptr;
    if(!settled||tail||r.second>=53500)return;
    if(ambient&&now-shownAt<(strolling?4200u:3200u))return;
    ambient=nullptr;strolling=false;
    if(tapNote){ambient=tapNote;tapNote=nullptr;}
    else if(powerNote){ambient=powerNote;powerNote=nullptr;}
    else ambient=calendar(r);
    if(!ambient&&now-idleAt>=180000){ambient="still here btw";idleAt=now;}
    if(!ambient&&now-walkAt>=walkDelay){
      pick(Topic::Stroll,seed);strolling=true;ambient=pair.first;
    }
    if(ambient){shownAt=walkAt=now;walkDelay=26000+seed%30001;}
  }
  const char* walkingLine(uint32_t now)const{
    if(tail)return tail;
    if(!ambient)return nullptr;
    return strolling&&now-shownAt>=2100?pair.second:ambient;
  }
};
}
