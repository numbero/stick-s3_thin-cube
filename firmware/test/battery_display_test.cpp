#include "../src/battery_display.h"
#include "../src/battery_curve_reference.h"
#include <cassert>
#include <cstdio>

struct Replay {
  BatteryGauge gauge;
  BatteryDisplay display;
  uint32_t now;
  explicit Replay(uint32_t start=0):now(start){
    gauge.setOtaCurve(&ReferenceBattery::Curve);
  }
  int sample(int mv,int source,uint32_t dt=1000){
    now+=dt;
    gauge.sample(now,mv,source);
    display.sample(now,source,gauge);
    return display.level(now,gauge);
  }
  void seed(int mv=3855,int source=1){
    for(int i=0;i<7;++i){
      const int level=sample(mv,source);
      assert(level==(i<4?-1:BatteryGauge::voltageLevel(mv)));
      assert(!display.approximate(now));
    }
  }
};

int main(){
  // Dec 8 USB removal. Check frames between readings, including sample jitter.
  for(uint32_t start:{0u,UINT32_MAX-9500u}){
    Replay r(start);r.seed();
    const int raw[]={3812,3796,3804,3808,3808,3804,3808,3800,3792,3806};
    const unsigned dt[]={1012,1018,1003,1015,1018,1010,1013,1000,1012,1012};
    const int expected[]={69,69,69,69,68,67,66,65,64,63};
    for(int i=0;i<10;i++){
      for(unsigned t=0;t<dt[i];++t)
        assert(r.display.level(r.now+t,r.gauge)==(i?expected[i-1]:69));
      assert(r.sample(raw[i],0,dt[i])==expected[i]);
      assert(r.display.approximate(r.now)==(i<9));
      assert(r.gauge.level(r.now)==(i<4?-1:63));
      assert(r.gauge.otaLevel(r.now)<50);
    }
  }
  {
    Replay r;r.seed(3835);
    for(int expected:{66,66,66,66,65,64,63})assert(r.sample(3800,0)==expected);
    for(int expected:{63,63,63,63,64,65,66,67})assert(r.sample(3842,1)==expected);
    assert(!r.display.approximate(r.now));
  }
  {
    Replay r;r.seed(4100);
    assert(r.sample(4072,0)==100 && r.display.approximate(r.now));
    assert(r.sample(-1,0)==-1 && !r.display.approximate(r.now));
    assert(r.sample(4072,0)==-1);
  }
  {
    Replay r;r.seed();
    for(int i=0;i<5;i++)assert(r.sample(3840,i%2)==69);
    assert(!r.display.approximate(r.now+1000));
    assert(r.sample(3840,1)==-1); // No valid baseline after repeated edges.
    assert(r.sample(3840,0)==-1);
  }
  {
    Replay r;r.seed();
    assert(r.sample(3810,0)==69);
    assert(r.sample(3810,-1)==-1 && !r.display.approximate(r.now));
    assert(r.sample(3810,0)==-1);
    Replay stale;stale.seed();
    assert(stale.sample(3810,0,3000)==-1);
    Replay jump;jump.seed();
    assert(jump.sample(3680,0)==-1);
    Replay large;large.seed();
    for(int i=0;i<4;++i)assert(large.sample(3800,0)==69);
    assert(large.sample(3800,0)==62 && !large.display.approximate(large.now));
  }
  {
    Replay r;r.seed(3804,0);
    for(int i=0;i<4;++i){
      assert(r.sample(3852,1)==63);
      assert(r.gauge.otaLevel(r.now)==-1); // UI cannot authorize an update.
    }
    assert(r.sample(3852,1)==64 && r.display.approximate(r.now));
    assert(r.sample(3852,1,2000)==65);
    assert(r.sample(3852,1,2000)==66);
    assert(r.sample(3852,1,2000)==67);
    assert(r.sample(3852,1,2000)==69 && !r.display.approximate(r.now));
  }
  {
    Replay r;r.seed();
    assert(r.sample(3810,0)==69);
    assert(r.sample(3380,0)==-1 && !r.display.approximate(r.now));
    for(int i=0;i<8;++i){
      const int shown=r.sample(3380,0);
      assert(shown==r.gauge.level(r.now));
      assert(!r.display.approximate(r.now));
    }
    assert(r.gauge.low(r.now));
  }
  {
    ChargeIndicator c;
    c.sample(0,1,true,true);c.sample(1000,1,true,true);assert(!c.charging);
    c.sample(2000,1,true,true);assert(c.known && c.charging);
    c.sample(3000,0,true,true);assert(c.known && !c.charging);
    c.sample(4000,1,true,true);assert(!c.charging);
    c.sample(5000,1,true,false);c.sample(6000,1,true,false);assert(!c.charging);
    c.sample(7000,1,true,true);c.sample(9000,1,true,true);assert(c.charging);
    c.sample(10000,1,false,true);assert(!c.known && !c.charging);
    c.sample(11000,1,true,true);c.sample(14000,1,true,true);assert(!c.charging);
    c.sample(16000,1,true,true);assert(c.charging);
    c.sample(17000,-1,true,true);assert(!c.known && !c.charging);
  }
  puts("Battery display transitions, bounded warmup, low/OTA independence and charge indication passed");
}
