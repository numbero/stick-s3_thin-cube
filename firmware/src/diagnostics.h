#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ui_status.h"

namespace Diagnostics {
struct Timeout {
  uint32_t last=0;
  bool expired(uint32_t now,bool activity){
    if(activity)last=now;
    return uint32_t(now-last)>=60000;
  }
};

enum class Voice { Ready, Muted, Off, Waiting, Limited };
inline Voice voiceStatus(const UIStatus::VoiceInputs& input,const char* block){
  if(input.muted)return Voice::Muted;
  if(!input.connected)return Voice::Waiting;
  if(!input.allowed)return Voice::Off;
  if(input.sleeping||!input.audioReady||!input.calibrated||
     (input.captureDemand&&!input.captureReady)||strcmp(block,"invert")!=0)return Voice::Limited;
  return Voice::Ready;
}

inline void uptime(char* out,size_t size,uint64_t seconds){
  const unsigned minutes=unsigned(seconds/60);
  if(minutes>=1440)snprintf(out,size,"%ud %02uh",minutes/1440,minutes/60%24);
  else if(minutes>=60)snprintf(out,size,"%uh %02um",minutes/60,minutes%60);
  else snprintf(out,size,"%um %02us",minutes,unsigned(seconds%60));
}

constexpr int rowY(bool wide,int index){
  return wide?26+22*(index%4):32+20*index+10*(index/3);
}
}
