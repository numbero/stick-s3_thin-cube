#include <initializer_list>
#include "../src/desk_clock_render.h"
#include <cassert>
#include <cstring>
#include <ctime>
#include <string>
#include <set>
using namespace DeskClock;
struct Bounds {
  int count=0;
  void fillRect(int x,int y,int w,int h,uint16_t color){
    assert(x>=0&&y>=0&&x+w<=240&&y+h<=135);
    if(color==5&&y<18)assert(x>=132&&x+w<=185);
    ++count;
  }
};
int main(){
  Clock clock;Reading r;Sample sample;
  assert(!clock.read(0,r));
  assert(!sample.parse(NAN,480)&&!sample.parse(1700000000000.,841)&&!sample.parse(1700000000000.,-721));
  assert(!sample.parse(1700000000000.,NAN)&&!sample.parse(1700000000000.,.5));
  for(int zone:{-720,-210,0,345,480,840}){
    assert(sample.parse(1577836800000.,zone));clock.sync(sample,0);
    for(int64_t d=0;d<29219;++d){
      const int64_t delta=d*86400000+12345;
      time_t stamp=(sample.utc+delta)/1000+zone*60;
      auto ref=*gmtime(&stamp);
      assert(clock.read(delta,r));
      assert(r.hour==ref.tm_hour&&r.minute==ref.tm_min&&r.second==12345&&r.month==ref.tm_mon+1&&r.day==ref.tm_mday&&r.weekday==ref.tm_wday);
    }
    if(zone==345)assert(!strcmp(r.zone,"UTC+5:45"));
    if(zone==-210)assert(!strcmp(r.zone,"UTC-3:30"));
    if(zone==480)assert(!strcmp(r.zone,"UTC+8"));
    if(zone==0)assert(!strcmp(r.zone,"UTC"));
    if(zone==-720)assert(!strcmp(r.zone,"UTC-12"));
    if(zone==840)assert(!strcmp(r.zone,"UTC+14"));
  }
  Motion m;
  Bounds screen;
  const uint32_t start=UINT32_MAX-50000;
  bool peek=false,hour=false,minute=false,catchup=false;
  std::string caption;
  auto draw=[&](uint32_t now){
    caption.clear();
    int fields=0;
    render(screen,[&](const char* s,int x,int y,uint16_t color){
      assert(x+strlen(s)*6<=240&&y+8<=135);
      if(y==122&&x==(m.quiet?12:26))caption=s;
      if(m.quiet&&y>7)assert(y==122&&x==12&&!strcmp(s,"zzz..."));
      if(y==7){
        const int positions[]={10,38,78,132};
        assert(fields<3&&x==positions[fields]&&color==8+fields);
        assert(x+strlen(s)*6<=size_t(positions[fields+1]));
        ++fields;
      }
    },{0,1,2,3,4,5,6,7,8,9,10},r,m,now);
    assert(fields==3);
    if(m.quiet)assert(caption=="zzz...");
  };
  for(int zone=-720;zone<=840;++zone){
    assert(sample.parse(1577836800000.,zone));clock.sync(sample,0);
    assert(clock.read(0,r));draw(0);
  }
  for(uint32_t ms=0;ms<240000;ms+=40){
    uint32_t now=start+ms;
    r.minute=(59+ms/60000)%60;r.second=ms%60000;
    if(ms==12000){assert(m.act==Act::Peek);m.button(now,'A',0);assert(m.act==Act::Caught);}
    if(ms==20000)m.button(now,'B',0);
    if(ms==20800){m.button(now,'A',0);assert(m.act==Act::Jump);}
    if(ms==31000||ms==37000)m.button(now,'Q',0);
    m.tick(now,r,0);draw(now);
    if(ms==34000)assert(m.act==Act::Quiet);
    if(ms==18000||ms==26000||ms==42000||ms==67000)assert(m.x==Motion::marker(r.second));
    assert(m.x>=20&&m.x<=220);
    peek|=m.act==Act::Peek;hour|=m.act==Act::Hour;minute|=m.act==Act::Minute;catchup|=m.chasing;
  }
  assert(peek&&hour&&minute&&catchup);
  std::set<std::string> seen;
  for(unsigned i=0;i<6;++i){
    m=Motion{};r.second=10000;r.minute=1;
    m.tick(0,r,0);m.button(1,'A',2*i+1);
    assert(m.act==Act::Nap);draw(1);seen.insert(caption);
    const auto first=caption;
    for(unsigned t=2;t<1421;t+=20){
      m.tick(t,r,t);draw(t);assert(caption==first);
    }
    draw(1421);assert(caption=="back online!");
    m.button(1500,'Q',0);draw(1500);
    m.button(1600,'Q',0);m.tick(2600,r,0);
    r.minute=59;r.second=58100;m.tick(3700,r,i);
    assert(m.act==Act::Hour);
    r.minute=0;r.second=480;m.tick(4700,r,i);draw(4700);
    assert(caption!=first&&caption==m.napLine);
  }
  assert((seen==std::set<std::string>{"just a nap...","five more mins...","recharging...",
    "dreaming in code","brain offline...","zzz..."}));
  for(int i=0;i<3;i++)for(auto act:{Act::Peek,Act::Caught,Act::Wave,Act::Nap,Act::Jump}){
    m.spot=i;m.set(act,0);
    for(int ms=0;ms<(act==Act::Caught?2400:4400);ms+=10){m.x=20+ms%201;draw(ms);}
  }
  printf("Clock: UTC offsets, 80 years, wrap, interactions and %d raster operations passed\n",screen.count);
}
