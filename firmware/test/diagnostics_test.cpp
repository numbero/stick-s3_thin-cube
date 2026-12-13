#include "../src/diagnostics.h"
#include <cassert>

int main(){
  using namespace Diagnostics;
  Timeout timer;
  timer.last=UINT32_MAX-100;
  assert(!timer.expired(timer.last+59999,false));
  assert(timer.expired(timer.last+60000,false));
  assert(!timer.expired(70000,true));
  assert(!timer.expired(129999,false));
  assert(timer.expired(130000,false));

  UIStatus::VoiceInputs voice(false,false,true,true,true,false,true,false,false);
  assert(voiceStatus(voice,"invert")==Voice::Ready);
  assert(voiceStatus(voice,"rearm")==Voice::Limited);
  voice.captureDemand=true;
  assert(voiceStatus(voice,"microphone")==Voice::Limited);
  voice.allowed=false;
  assert(voiceStatus(voice,"disabled")==Voice::Off);
  voice.connected=false;
  assert(voiceStatus(voice,"disconnected")==Voice::Waiting);
  voice.muted=true;
  assert(voiceStatus(voice,"muted")==Voice::Muted);

  char buf[20];
  uptime(buf,sizeof(buf),59);assert(!strcmp(buf,"0m 59s"));
  uptime(buf,sizeof(buf),3600);assert(!strcmp(buf,"1h 00m"));
  uptime(buf,sizeof(buf),86400);assert(!strcmp(buf,"1d 00h"));
  uptime(buf,sizeof(buf),50*86400);assert(!strcmp(buf,"50d 00h"));
  for(int i=0;i<8;++i){
    assert(rowY(false,i)>23&&rowY(false,i)+8<240-22);
    assert(rowY(true,i)>17&&rowY(true,i)+8<135-22);
    if(i)assert(rowY(false,i)>=rowY(false,i-1)+8);
    if(i%4)assert(rowY(true,i)>=rowY(true,i-1)+8);
  }
}
