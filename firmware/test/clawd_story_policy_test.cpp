#include "../src/clawd_story_policy.h"
#include "../src/idle_power.h"
#include <initializer_list>
#include <assert.h>
#include <stdio.h>
using namespace ClawdStory;
Inputs safe(){Inputs in;in.awake=true;in.home=true;in.takeover=false;in.motionHealthy=true;
  in.manualSafe=true;in.battery=80;in.quietMs=13000;in.stableMs=4000;in.sleepRemainingMs=21000;return in;}
int main(){
  {
    // Diagnostic A must reach every story exactly once, then wrap, while old
    // USB numbers retain their identity and invalid input cannot start a clip.
    assert(Count==14);assert(demoCommand("1")==Id::Repair);assert(demoCommand("5")==Id::Hole);
    assert(demoCommand("10")==Id::Garden);assert(demoCommand("13")==Id::Portal);
    for(const char* text:{"","0","15","255","-1","1x","1 2","stop"})assert(demoCommand(text)==Id::None);
    Id cursor=Id::Repair;bool seen[Count]={};unsigned common=0,special=0;
    for(unsigned i=0;i<Count;i++){
      assert(valid(cursor)&&!seen[unsigned(cursor)]);seen[unsigned(cursor)]=true;
      if(rare(cursor))special++;else common++;
      cursor=demoNext(cursor);
    }
    assert(cursor==Id::Repair&&common==9&&special==5);
    assert(!valid(Id::Count)&&!valid(Id::None));
  }
  {
    Policy p;p.begin(500,0);assert(p.opportunityAt()==10*Policy::Minute);
    p.begin(500,10*Policy::Minute);assert(p.opportunityAt()==20*Policy::Minute);
    auto in=safe();p.update(500,in,0);p.update(1500,in,0);assert(p.awakeMs()==1000);
    in.awake=false;p.update(2500,in,0);p.update(3002500,in,0);assert(p.awakeMs()==2000);
    in.awake=true;p.update(3003500,in,0);assert(p.awakeMs()==2000);
    p.update(3004500,in,0);assert(p.awakeMs()==3000);
  }
  {
    Policy p;p.begin(0,0);auto in=safe();p.update(0,in,0);
    assert(p.update(600000-1,in,0)==Event::None);
    in.interrupt=true;assert(p.update(600000,in,0)==Event::None);
    in.interrupt=false;in.quietMs=11999;assert(p.update(600001,in,0)==Event::None);
    in.quietMs=12000;in.stableMs=2999;assert(p.update(600002,in,0)==Event::None);
    in.stableMs=3000;in.sleepRemainingMs=8999;assert(p.update(600003,in,0)==Event::None);
    in.sleepRemainingMs=9000;assert(p.update(600004,in,0)==Event::Started);
    const auto id=p.current();in.interrupt=true;
    assert(p.update(600005,in,0)==Event::Cancelled);assert(p.cooling(id));
    assert(p.opportunityAt()==p.elapsedMs()+10*Policy::Minute);
  }
  {
    // The battery timer can come due while asleep, but it never lights the panel.
    Policy p;auto in=safe();in.awake=in.home=false;in.sleepingHome=true;
    p.update(0,in,0);
    assert(p.update(700000,in,0)==Event::None);
    assert(!p.playing()&&!p.deskShow()&&p.awakeMs()==0);
    in.awake=in.home=true;in.sleepingHome=false;in.quietMs=0;
    assert(p.update(700001,in,0)==Event::None);
    in.quietMs=12000;assert(p.update(712001,in,0)==Event::Started);
    assert(!p.deskShow());
  }
  {
    // External power, including full charge. The 5 min blank-screen threshold
    // and the 10 min deep sleep threshold must not stop the desktop clock.
    Policy p;auto in=safe();in.source=1;in.battery=100;in.charging=false;
    in.awake=in.home=false;in.sleepingHome=true;in.sleepRemainingMs=0;
    p.update(0,in,5*Policy::Minute);
    assert(p.opportunityAt()==8*Policy::Minute);
    assert(p.update(479999,in,0)==Event::None);
    assert(p.update(480000,in,0)==Event::Started&&p.deskShow());
    assert(p.restFraction(480000)==1&&p.elapsed(480000)==0);
    in.charging=true;assert(p.update(480300,in,0)==Event::None);
    assert(p.restFraction(480300)>0&&p.restFraction(480850)<0);
    const auto end=480850+duration(p.current());
    assert(p.elapsed(end)==duration(p.current())&&p.restFraction(end)==0);
    assert(p.update(end+949,in,0)==Event::None&&p.restFraction(end+949)>.99f);
    in.charging=false;assert(p.update(500000,in,0)==Event::Finished);
    assert(!p.deskShow()&&p.opportunityAt()==680000);
    in.takeover=true;assert(p.update(680000,in,0)==Event::None);
    in.takeover=false;in.sleepingHome=false;assert(p.update(681000,in,0)==Event::None);
    in.sleepingHome=true;assert(p.update(682000,in,0)==Event::Started);
    in.source=-1;assert(p.update(682001,in,0)==Event::Cancelled&&!p.deskShow());
    in.source=0;assert(p.update(682100,in,0)==Event::None);
    assert(p.opportunityAt()==1282100);
    assert(p.update(1282101,in,0)==Event::None);
    in.source=1;p.update(1282200,in,0);
    assert(p.update(1462200,in,0)==Event::Started);
    in.source=0;assert(p.update(1462300,in,0)==Event::Cancelled&&!p.deskShow());
  }
  {
    // Exactly one draw per isolated click or settled everyday wake.
    unsigned taps=0,wakes=0;
    for(unsigned r=0;r<100;r++){
      Surprises chance;
      taps+=chance.poll(100,true,true,false,r)==Trigger::Tap;
      assert(chance.poll(250,true,true,false,0)==Trigger::Timer);
      assert(chance.poll(1949,true,true,false,0)==Trigger::Timer);
      assert(chance.poll(3649,true,true,false,0)==Trigger::Tap);
      chance.wake(5000);
      assert(chance.poll(6099,false,true,true,0)==Trigger::Timer);
      assert(chance.poll(6100,false,true,false,0)==Trigger::Timer);
      wakes+=chance.poll(6200,false,true,true,r)==Trigger::Wake;
      assert(chance.poll(6201,false,true,true,0)==Trigger::Timer);
      chance.wake(8000);chance.poll(8001,false,false,false,0);
      assert(chance.poll(9200,false,true,true,0)==Trigger::Timer);
    }
    assert(taps==15&&wakes==5);
    for(auto trigger:{Trigger::Tap,Trigger::Wake}){
      Policy p;auto in=safe();in.home=false;in.interactive=true;in.trigger=trigger;
      in.interrupt=trigger==Trigger::Tap;in.quietMs=in.stableMs=0;
      assert(p.update(0,in,0)==Event::Started);
      in.trigger=Trigger::Timer;in.interrupt=false;
      assert(p.update(1,in,0)==Event::None);
      in.interrupt=true;assert(p.update(2,in,0)==Event::Cancelled);
      in.trigger=trigger;in.takeover=true;assert(p.update(3,in,0)==Event::None);
    }
  }
  {
    Policy p;p.begin(0,0);auto in=safe();p.update(0,in,0);
    in.battery=20;assert(p.update(1200000,in,0)==Event::None);
    in.battery=24;assert(p.update(1200001,in,0)==Event::None);
    in.battery=-1;in.charging=true;assert(p.update(1200002,in,0)==Event::None);
    in.battery=25;in.charging=false;assert(p.update(1200003,in,0)==Event::Started);
    in.motionHealthy=false;assert(p.update(1200004,in,0)==Event::Cancelled);
    p.begin(0,0);in=safe();in.battery=19;in.charging=true;p.update(0,in,0);
    assert(p.update(1200000,in,0)==Event::Started);
    in.charging=false;assert(p.update(1200001,in,0)==Event::Cancelled);
  }
  {
    // Simulate ten hours in each power mode. No old two-per-hour cap,
    // no back-to-back duplicates and no exhaustion of the common pool.
    for(int source:{0,1}){
      Policy p;auto in=safe();in.source=source;
      p.update(0,in,0);
      uint32_t random=7,finished=0,lastEnd[Count]={};unsigned starts=0;
      Id previous=Id::None;
      for(uint32_t now=1000;now<=10*Policy::Hour;now+=1000){
        random=random*1664525u+1013904223u;
        const auto id=p.current();const auto event=p.update(now,in,random);
        if(event==Event::Started){
          const auto active=p.current();assert(active!=previous);
          assert(now-finished>=(source?3:10)*Policy::Minute);
          assert(now-finished<=(source?8:20)*Policy::Minute+1000);
          if(lastEnd[unsigned(active)])assert(now-lastEnd[unsigned(active)]>=(rare(active)?30:15)*Policy::Minute);
          starts++;
        }else if(event==Event::Finished){
          previous=id;finished=now;lastEnd[unsigned(id)]=now;
        }
      }
      assert(starts>=(source?70u:29u));
    }
  }
  {
    // Rare pool is gated by accumulated awake time, not a sleeping wall clock.
    Policy p;p.begin(0,0);auto in=safe();in.quietMs=0;p.update(0,in,0);
    p.update(Policy::Hour,in,0);in.quietMs=13000;
    assert(p.update(Policy::Hour+1,in,0)==Event::Started);assert(rare(p.current()));
  }
  {
    // Context changes weights within a category, not the 10% category share.
    unsigned baseGravity=0,preferredGravity=0,rareCount=0,selected[Count]={};
    for(uint32_t random=0;random<10000;random++){
      for(unsigned preferred=0;preferred<2;preferred++){
        Policy p;p.begin(0,0);auto in=safe();p.update(0,in,0);
        in.preferGravity=preferred;
        assert(p.update(Policy::Hour,in,random)==Event::Started);
        selected[unsigned(p.current())]++;
        if(preferred&&rare(p.current()))rareCount++;
        if(p.current()==Id::Gravity){if(preferred)preferredGravity++;else baseGravity++;}
      }
    }
    assert(rareCount==1000);assert(baseGravity>=150&&baseGravity<=250);
    assert(preferredGravity>=260&&preferredGravity<=410);assert(preferredGravity>baseGravity*1.3f);
    for(unsigned count:selected)assert(count>0);
  }
  {
    Policy p;p.begin(0,0);auto in=safe();p.update(0,in,0);in.takeover=true;
    for(unsigned i=0;i<Count;i++){
      const auto id=Id(i);assert(p.startDemo(id,i*20000,in,0));assert(p.isDemo());
      assert(p.update(i*20000+duration(id),in,0)==Event::Finished);assert(!p.cooling(id));
    }
    const uint32_t now=Count*20000;
    in.manualSafe=false;assert(!p.startDemo(Id::Portal,now,in,0));
    in.manualSafe=true;assert(p.startDemo(Id::Portal,now,in,0));in.manualInterrupt=true;
    assert(p.update(now+1,in,0)==Event::Cancelled);
    in.manualInterrupt=false;assert(p.startDemo(Id::Portal,now+2,in,0));in.battery=20;
    assert(p.update(now+3,in,0)==Event::Cancelled);
    in.battery=23;p.update(now+4,in,0);assert(!p.startDemo(Id::Portal,now+4,in,0));
    in.battery=25;p.update(now+5,in,0);assert(p.startDemo(Id::Portal,now+5,in,0));
  }
  {
    Policy p;p.begin(0,0);auto in=safe();p.update(0,in,0);in.takeover=true;
    Id cursor=Id::Repair;
    for(unsigned i=0;i<=Count;i++){
      assert(p.startDemo(cursor,i*100,in,0));assert(p.current()==cursor);
      assert(!p.cooling(cursor));cursor=demoNext(cursor);
    }
    assert(p.current()==Id::Repair);assert(p.cancel(0)==Event::Cancelled);assert(!p.playing());
    // Charger indication can change while a manually requested preview stays
    // on the same input. Actual input changes still use manualInterrupt.
    in.charging=true;assert(p.startDemo(Id::Garden,2000,in,0));
    in.charging=false;in.interrupt=true;
    assert(p.update(6000,in,0)==Event::None);assert(p.current()==Id::Garden);
    in.manualInterrupt=true;assert(p.update(6001,in,0)==Event::Cancelled);
  }
  {
    Policy p;p.begin(0xfffffff0u,0);auto in=safe();p.update(0xfffffff0u,in,0);
    p.update(24,in,0);assert(p.awakeMs()==40);p.update(23,in,0);assert(p.awakeMs()==40);
    assert(p.startDemo(Id::Sticker,0xffffff00u,in,0));assert(p.elapsed(0x100)==512);
    // Drawing never resets the existing visual/standby/power-off deadlines.
    IdlePowerPolicy power;power.activity(0);assert(petIdleSleepDue(30001,power.lastActivity,31,false,false,false));
    assert(power.update(300000,false,false,true)==IdlePowerPolicy::Action::Sleep);
    assert(power.update(600000,false,true,true)==IdlePowerPolicy::Action::None);
    assert(power.deepSleepDue(power.elapsed(600000)));
    assert(power.update(1200000,false,true,true)==IdlePowerPolicy::Action::PowerOff);
  }
  puts("14 stories: 10h battery/USB simulation, tap and wake probabilities, priority, cooldown and wrap passed");
}
