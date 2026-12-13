#pragma once
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "desk_clock_thoughts.h"

namespace DeskClock {
// Wall time is independent of audio sample clocks and millis() wrap.
struct Sample {
  int64_t utc=0;
  int offset=0;
  bool parse(double stamp,double minutes){
    if(!(stamp>=1577836800000. && stamp<4102444800000. && minutes>=-720 && minutes<=840)
       ||stamp!=trunc(stamp)||minutes!=trunc(minutes))return false;
    utc=int64_t(stamp);offset=int(minutes);return true;
  }
};
struct Reading {
  int32_t dateKey=0;
  int hour=0,minute=0,second=0,month=1,day=1,weekday=0;
  char zone[12]={};
};
struct Clock {
  Sample sample;
  int64_t received=0;
  void sync(Sample s,int64_t mono){
    if(s.utc){sample=s;received=mono;}
  }
  bool read(int64_t mono,Reading& r)const{
    if(!sample.utc||mono<received)return false;
    const int64_t local=sample.utc+(mono-received)+sample.offset*60000LL;
    r.hour=local/3600000%24;r.minute=local/60000%60;r.second=local%60000;
    int days=int(local/86400000);
    r.dateKey=days;
    r.weekday=(days+4)%7;
    // Avoid the ESP32 toolchain's signed 32-bit time_t boundary.
    int year=1970;
    auto leap=[](int y){return y%4==0&&(y%100!=0||y%400==0);};
    while(days>=365+leap(year)){days-=365+leap(year);++year;}
    const int lengths[]={31,28+leap(year),31,30,31,30,31,31,30,31,30,31};
    int m=0;
    while(days>=lengths[m]){days-=lengths[m];++m;}
    r.month=m+1;r.day=days+1;
    const int n=sample.offset<0?-sample.offset:sample.offset;
    const char sign=sample.offset<0?'-':'+';
    if(n%60)snprintf(r.zone,sizeof(r.zone),"UTC%c%d:%02d",sign,n/60,n%60);
    else if(n)snprintf(r.zone,sizeof(r.zone),"UTC%c%d",sign,n/60);
    else snprintf(r.zone,sizeof(r.zone),"UTC");
    return true;
  }
};
inline Clock& wall(){static Clock value;return value;}

enum class Act {Walk,Wave,Nap,Reverse,Dash,Jump,Peek,Caught,Minute,Hour,Quiet};
struct Motion {
  Thoughts thoughts;
  const char* wakeLine="back online!";
  const char* napLine=nullptr;
  void pickNapLine(uint32_t seed){
    static const char* const lines[]={
      "just a nap...","five more mins...","recharging...",
      "dreaming in code","brain offline...","zzz..."
    };
    constexpr unsigned count=sizeof(lines)/sizeof(lines[0]);
    // The low bit already chose the A-button action. Keep this draw independent.
    unsigned pick=(seed>>1)%(napLine?count-1:count);
    static const char* const wakes[]={"missed me?","is it monday?","fully charged!","it compiled!","i was thinking","back online!"};
    static_assert(sizeof(wakes)/sizeof(wakes[0])==count,"missing wake lines");
    for(unsigned i=0;i<count;++i){
      if(lines[i]==napLine)continue;
      if(pick--==0){napLine=lines[i];wakeLine=wakes[i];return;}
    }
  }
  Act act=Act::Walk;
  uint32_t last=0,start=0,delayAt=0,delayMs=0,landed=0;
  bool initialized=false,quiet=false,chasing=false,justLanded=false;
  float x=20,stride=0;
  int dir=1,spot=0,choice=2;
  static float marker(int ms){return 20+ms/300.f;}
  void set(Act next,uint32_t now){
    thoughts.ambient=thoughts.tail=nullptr;
    thoughts.strolling=false;
    if(next==Act::Walk&&(act==Act::Jump||act==Act::Dash||act==Act::Wave||act==Act::Nap||act==Act::Reverse)){
      thoughts.tail=act==Act::Nap?wakeLine:thoughts.pair.second;
      thoughts.tailAt=now;
    }
    act=next;start=now;chasing=justLanded=false;
  }
  void schedule(uint32_t now,uint32_t seed){
    delayAt=now;delayMs=38000+seed%42001;
  }
  void button(uint32_t now,char key,uint32_t seed){
    thoughts.press(now,key);
    schedule(now,seed);
    if(key=='Q'){quiet=!quiet;set(quiet?Act::Quiet:Act::Walk,now);return;}
    quiet=false;
    if(key=='B'){thoughts.pick(Topic::Dash,seed);set(Act::Dash,now);}
    else if(act==Act::Dash&&now-start<2700){thoughts.pick(Topic::Jump,seed);set(Act::Jump,now);}
    else if(act==Act::Peek&&now-start>=920&&now-start<3300)set(Act::Caught,now);
    else{
      choice=(choice+1+int(seed%2))%3;
      if(choice==1)pickNapLine(seed);
      else thoughts.pick(choice==0?Topic::Wave:Topic::Reverse,seed);
      set(choice==0?Act::Wave:choice==1?Act::Nap:Act::Reverse,now);
    }
  }
  void tick(uint32_t now,const Reading& r,uint32_t seed,int input=-1,int battery=-1){
    const float target=marker(r.second);
    const float dt=fminf(.08f,(now-last)*.001f);
    if(!initialized||now-last>1500){
      initialized=true;x=target;set(quiet?Act::Quiet:Act::Walk,now);
      thoughts.reset(now,seed);
      delayAt=now;delayMs=10000+seed%6001;
    }
    last=now;
    if(quiet)return;
    thoughts.power(now,input,battery);
    const uint32_t age=now-start;
    if(justLanded&&now-landed>=1400)justLanded=false;
    switch(act){
      case Act::Peek:if(age<4400)return;break;
      case Act::Caught:if(age<2400)return;break;
      case Act::Minute:case Act::Hour:{
        if(r.second<(act==Act::Hour?2800:2250)||r.second>=58100){
          float gap=(act==Act::Hour?156:205)-x;
          if(fabsf(gap)>.1f){
            dir=gap>0?1:-1;x+=dir*fminf(fabsf(gap),dt*155);stride+=dt*22;
          }
          return;
        }
        break;
      }
      case Act::Wave:case Act::Nap:if(age<2250)return;break;
      case Act::Dash:case Act::Jump:case Act::Reverse:{
        if(age<(act==Act::Dash?2700u:act==Act::Jump?1300u:2250u)){
          float speed=act==Act::Dash?55:act==Act::Jump?42:age<1000?-18:18;
          x+=speed*dt*dir;
          if(x>220||x<20){x=x>220?440-x:40-x;dir=-dir;}
          stride+=dt*(speed>25?23:10);return;
        }
        break;
      }
      default:break;
    }
    if(act!=Act::Walk)set(Act::Walk,now);
    if(r.second>=58100&&now-start>2000){
      if(r.minute==59)pickNapLine(seed);
      thoughts.pick(r.minute==59?Topic::Hour:Topic::Minute,seed);
      set(r.minute==59?Act::Hour:Act::Minute,now);return;
    }
    float gap=target-x,d=fabsf(gap);
    float pace=fminf(115,fminf(10+2.35f*d,sqrtf(420*d)));
    if(d<=fmaxf(.55f,dt*pace)){
      if(chasing){justLanded=true;landed=now;chasing=false;}
      x=target;dir=1;stride+=dt*5.5f;
      if(now-delayAt>=delayMs&&r.second>4000&&r.second<52000&&!thoughts.ambient&&!thoughts.tail){
        thoughts.pick(Topic::Peek,seed);
        spot=(spot+1+int(seed%2))%3;set(Act::Peek,now);schedule(now,seed);
      }
    }else{
      chasing=true;dir=gap>0?1:-1;x+=dir*dt*pace;stride+=dt*(12+fminf(14,pace*.22f));
    }
    if(act==Act::Walk)thoughts.walk(now,r,seed,!chasing&&!justLanded);
    if(stride>628.f)stride-=628.f;
  }
};
}
