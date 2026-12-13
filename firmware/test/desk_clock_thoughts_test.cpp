#include "../src/desk_clock.h"
#include <cassert>
#include <cstring>
#include <initializer_list>
using namespace DeskClock;
static bool eq(const char* a,const char* b){return a&&b&&strcmp(a,b)==0;}
int main(){
  Thoughts t;
  for(unsigned topic=0;topic<unsigned(Topic::Count);++topic){
    unsigned counts[3]={};
    for(unsigned i=0;i<100;++i){
      auto old=t.previous[topic];
      t.pick(Topic(topic),i<<8);
      unsigned index=t.previous[topic]-1;
      assert(old!=index+1);++counts[index/2];
      const auto& pair=exchange(Topic(topic),index);
      assert(eq(pair.first,t.pair.first)&&eq(pair.second,t.pair.second));
      assert(strlen(pair.first)*6<=170&&strlen(pair.second)*6<=170);
    }
    assert(counts[0]==45&&counts[1]==30&&counts[2]==25);
  }
  Reading r;
  r.dateKey=21000;r.hour=11;r.minute=11;
  assert(eq(t.calendar(r),"make a wish!")&&!t.calendar(r));
  ++r.dateKey;assert(eq(t.calendar(r),"make a wish!"));
  r.hour=r.minute=0;assert(eq(t.calendar(r),"new day. new bugs."));
  r.hour=3;assert(eq(t.calendar(r),"you too?"));
  r.weekday=1;r.hour=8;assert(eq(t.calendar(r),"booting monday..."));
  r.weekday=5;r.hour=18;assert(eq(t.calendar(r),"deploy? on friday?"));
  assert(!t.calendar(r));
  r.hour=13;r.second=25000;
  t.reset(0,0);t.power(0,0,98);t.power(200,-1,-1);t.power(300,1,98);
  t.walk(350,r,1,false);assert(!t.ambient);
  t.walk(500,r,1,true);assert(eq(t.ambient,"unlimited power!"));
  t.power(1000,1,100);t.walk(3800,r,1,true);
  assert(eq(t.ambient,"fully caffeinated"));
  t.power(4200,1,99);t.power(4300,1,100);assert(!t.powerNote);
  for(char k:{'A','B'}){
    const uint32_t a=UINT32_MAX-800;
    t=Thoughts{};t.reset(a,0);t.press(a,k);t.press(a+500,k);assert(!t.tapNote);
    t.press(a+1000,k);t.walk(a+2000,r,1,true);
    assert(eq(t.ambient,k=='A'?"am i a keyboard?":"tiny legs! please!"));
    t.press(a+2200,k);t.press(a+2500,k);t.press(a+2700,k);assert(!t.tapNote);
  }
  t.reset(0,0);t.walk(18000,r,0,true);assert(eq(t.walkingLine(18000),"counting ticks"));
  t.walk(20200,r,0,true);assert(eq(t.walkingLine(20200),"no drift today"));
  t.walk(180000,r,0,true);assert(eq(t.ambient,"still here btw"));
  Motion m;m.tick(0,r,0);m.tick(500,r,0);
  m.set(Act::Peek,500);m.thoughts.pick(Topic::Peek,0);
  auto lead=m.thoughts.pair.first;m.button(1800,'A',65<<8);
  assert(m.act==Act::Caught&&eq(lead,"checking for bugs")&&eq(m.thoughts.pair.second,"found a human!"));
  m.button(1900,'B',0);m.button(2000,'A',0);
  assert(m.act==Act::Jump&&eq(m.thoughts.pair.first,"testing gravity"));
  m.tick(2000,r,0);m.tick(3000,r,0);m.tick(3400,r,0);assert(eq(m.thoughts.tail,"still works."));
  m.button(3500,'Q',0);m.tick(3600,r,0,1,100);
  assert(m.quiet&&!m.thoughts.tail&&!m.thoughts.ambient);
  puts("Clock thoughts: 48 pairs, weights, repeat guard, contextual cues, bursts and quiet mode passed");
}
