#include "../src/clock_power.h"
#include "../src/idle_power.h"
#include "../src/desk_clock_render.h"
#include <cassert>
#include <cstdio>
#include <algorithm>

using namespace ClockPower;
using Action=IdlePowerPolicy::Action;
struct Screen {
  uint16_t pixels[240*135]={};
  void fillRect(int x,int y,int w,int h,uint16_t color){
    assert(x>=0&&x+w<=240&&y>=0&&y+h<=135);
    for(int j=y;j<y+h;j++)std::fill_n(pixels+j*240+x,w,color);
  }
};
static void simulate(bool quiet){
  Screen canvas,cache,lcd;
  DirtyFrame frame;
  DeskClock::Motion m;DeskClock::Reading r;
  m.quiet=quiet;r.hour=10;r.dateKey=1000;
  strcpy(r.zone,"UTC+8");
  uint64_t pixels=0;
  int frames=0;
  for(uint32_t ms=0;ms<120000;ms+=frameMs(true,m.quiet,m.act==DeskClock::Act::Walk&&!m.chasing)){
    r.minute=ms/60000;r.second=ms%60000;
    m.tick(ms,r,ms);
    canvas.fillRect(0,0,240,135,0);
    DeskClock::render(canvas,[&](const char* s,int x,int y,uint16_t color){
      // Each character occupies a native 6x8 cell. Vary the ink by glyph.
      for(;*s;++s,x+=6)canvas.fillRect(x,y,5,7,color+*s);
    },{0,1,2,3,4,5,6,7,8,9,10},r,m,ms);
    if(frames==20){frame.valid=false;lcd.fillRect(0,0,240,135,17);}
    frame.push(canvas.pixels,cache.pixels,[&](int x,int y,int w,int h){
      assert(x>=0&&x+w<=240&&y>=0&&y+h<=135);
      for(int row=y;row<y+h;row++){
        const int offset=row*240+x;
        std::copy_n(canvas.pixels+offset,w,lcd.pixels+offset);
      }
      pixels+=w*h;
    });
    assert(!memcmp(canvas.pixels,lcd.pixels,sizeof(lcd.pixels)));
    ++frames;
  }
  printf("Clock %s 120s: %d frames, %llu LCD pixels, no stale pixels\n",quiet?"quiet":"walk",frames,(unsigned long long)pixels);
  assert(frames<(quiet?250:2000));
  assert(pixels<uint64_t(frames)*240*135/4);
}
int main(){
  assert(frameMs(false,true,true)==33&&frameMs(true,false,false)==33);
  assert(extend(true,16,false)&&!extend(true,15,false)&&!extend(true,-1,false));
  assert(!extend(false,100,false)&&!extend(true,80,true));
  for(unsigned saved=0;saved<256;saved++){
    unsigned current=std::min(saved,std::max(12u,saved*35/100)),prev=current;
    for(unsigned ms=60000;ms<=62000;ms+=20){
      unsigned b=brightness(saved,current,ms);
      assert(b<=prev&&b>=std::min(12u,saved));prev=b;
    }
    assert(prev==std::min(saved,std::max(12u,saved*22/100)));
  }
  for(uint32_t start:{0u,0xffff0000u}){
    IdlePowerPolicy p;p.activity(start);
    for(unsigned sec=0;sec<900;sec++){
      const uint32_t now=start+1000*sec;
      assert(p.update(now,false,false,true,true)==Action::None);
      assert(!p.deepSleepDue(p.sleepAge(now)));
    }
    assert(p.update(start+899999,false,false,true,true)==Action::None);
    assert(p.update(start+900000,false,false,true,true)==Action::Sleep);
    assert(p.deepSleepDue(p.sleepAge(start+1200000)));
    assert(p.update(start+1800000,false,true,true,true)==Action::PowerOff);
    p.activity(start);
    assert(p.update(start+750000,false,false,true,true)==Action::None);
    assert(p.update(start+750010,false,false,true,false)==Action::Sleep);
    assert(!p.deepSleepDue(p.sleepAge(start+750010)));
    p.activity(start);assert(p.update(start+300000,false,false,true,false)==Action::Sleep);
    assert(p.update(start+310000,true,false,false,true)==Action::None);
    assert(p.sleepAge(start+310000)==0);
  }
  simulate(false);simulate(true);
}
