#pragma once
#include <stdint.h>
#include <string.h>

namespace ClockPower {
inline bool extend(bool visible,int battery,bool low){
  return visible&&battery>15&&!low;
}
inline uint8_t brightness(uint8_t saved,uint8_t current,uint32_t age){
  if(age<=60000)return current;
  const unsigned target=saved*22u/100;
  const unsigned floor=target<12?12:target;
  if(current<=floor)return current;
  const unsigned fade=age>=62000?2000:age-60000;
  return current-(current-floor)*fade/2000;
}
// Use the normal input/radio profile. Only slow the display while settled.
inline uint32_t frameMs(bool saving,bool quiet,bool walking){
  if(!saving)return 33;
  if(quiet)return 500;
  return walking?80:33;
}

// Compare RGB565 rows in the unused rotation buffer. The first frame after
// any other page or rotation must refresh the entire LCD.
struct DirtyFrame {
  static constexpr int Width=240,Height=135;
  bool valid=false;
  template<class Send>
  void push(const uint16_t* pixels,uint16_t* previous,Send send){
    if(!valid){
      memcpy(previous,pixels,Width*Height*2);
      send(0,0,Width,Height);
      valid=true;return;
    }
    int left=Width,right=0,top=Height,bottom=0;
    for(int y=0;y<Height;++y){
      const auto* src=pixels+y*Width;
      auto* dst=previous+y*Width;
      if(!memcmp(src,dst,Width*2))continue;
      int a=0,b=Width;
      while(a<left&&src[a]==dst[a])++a;
      while(b>right&&src[b-1]==dst[b-1])--b;
      left=a;right=b;
      if(y<top)top=y;
      bottom=y+1;
      memcpy(dst+a,src+a,(b-a)*2);
    }
    if(bottom)send(left,top,right-left,bottom-top);
  }
};
}
