#pragma once
#include "battery_gauge.h"

// Display only. The gauge still warms up from scratch on a source change.
// Never feed the temporary value back to OTA, sleep or low-voltage checks.
class BatteryDisplay {
 public:
  void sample(uint32_t now, int source, const BatteryGauge& gauge){
    const int target=gauge.level(now), mv=gauge.rawMillivolts();
    const bool continuous=uint32_t(now-sampleAt_)<=2000;
    const bool changed=source_>=0 && source!=source_;
    source_=source;
    sampleAt_=now;
    if(source<0 || mv<=3500 || gauge.low(now)){
      level_=-1;
      transitioning_=false;
      return;
    }
    // Start at the edge, not the previous voltage sample. Normal jitter
    // otherwise leaves a blank frame just before the fifth sample arrives.
    if(changed && continuous && level_>0 && !warming_){
      transitioning_=true;
      started_=now;
    }
    // Repeated plug events without a fresh estimate cannot extend warmup.
    if(warming_ && uint32_t(now-started_)>=BatteryGauge::StaleMs)transitioning_=false;
    warming_=target<0;
    const int rawDelta=BatteryGauge::voltageLevel(mv)-level_;
    if(continuous && approximate(now) && rawDelta>=-10 && rawDelta<=10){
      if(warming_)return;
      const int delta=target-level_;
      if(delta>=-6 && delta<=6 && delta!=0){
        level_+=delta>0?1:-1;
        if(level_!=target)return;
      }
    }
    transitioning_=false;
    level_=target;
  }

  bool approximate(uint32_t now) const {
    return transitioning_ && uint32_t(now-sampleAt_)<=2000 &&
           uint32_t(now-started_)<(warming_?BatteryGauge::StaleMs:12000u);
  }
  int level(uint32_t now, const BatteryGauge& gauge) const {
    return approximate(now)?level_:gauge.level(now);
  }

 private:
  int level_=-1, source_=-1;
  uint32_t sampleAt_=0, started_=0;
  bool transitioning_=false, warming_=false;
};

// Debounce CHG_STAT only within one confirmed external-power session.
struct ChargeIndicator {
  bool known=false, charging=false, candidate=false;
  uint32_t since=0, sampledAt=0;

  void sample(uint32_t now, int source, bool gpioOK, bool active){
    const bool gap=uint32_t(now-sampledAt)>2000;
    sampledAt=now;
    known=source>=0 && gpioOK;
    if(!known || source!=1 || gap){
      candidate=charging=false;
      since=now;
    }
    if(!known || source!=1)return;
    if(active!=candidate){candidate=active;since=now;}
    else if(uint32_t(now-since)>=2000)charging=active;
  }
};
