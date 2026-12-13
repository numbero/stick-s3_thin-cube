#include "../src/clawd_story_render.h"
#include "../src/clawd_words_render.h"
#include <cassert>
#include <set>
#include <string>
using namespace ClawdPlay;
struct Bounds {
  int marks=0;
  void fillRect(int x,int y,int w,int h,uint16_t){
    assert(x>=0&&x+w<=135&&y>=60&&y+h<=160);
    ++marks;
  }
};
int main(){
  ClawdWords::Gate home;
  home.awake=home.portrait=home.healthy=true;
  ClawdWords::Policy words;
  Player p;
  std::set<std::string> unique;
  unsigned frames=0;
  for(unsigned i=0;i<Count;i++){
    const auto& lines=script(Move(i));
    for(auto pair:{lines.say[0],lines.say[1],lines.after}){
      assert(unique.insert(std::string(pair.first)+" "+pair.second).second);
      for(auto line:{pair.first,pair.second})assert(strlen(line)>0&&strlen(line)<=20);
    }
    for(unsigned ms=0;ms<=Duration;ms+=10){
      Bounds screen;
      ClawdStoryRaster::Painter<Bounds>(screen,ClawdStory::Id::None,ms*.001f).play(Move(i));
      assert(screen.marks>0);
      ++frames;
    }
  }
  uint32_t now=0xffffff00u;
  unsigned last=Count;
  for(unsigned round=0;round<2;round++){
    unsigned seen=0;
    for(unsigned n=0;n<Count;n++){
      assert(p.press(now,round?0xffffffffu:0,home,words));
      const unsigned selected=unsigned(p.current);
      assert(last!=selected&&!(seen&(1u<<selected)));
      last=selected;seen|=1u<<selected;
      auto lines=script(p.current).say[round];
      words.update(now,home,ClawdWords::Event::None,0);
      assert(words.talking()&&!strcmp(words.text().line[0],lines.first)&&!strcmp(words.text().line[1],lines.second));
      now+=100;
    }
    assert(seen==Player::All);
  }
  now=p.started+Duration;
  p.update(now,home);words.update(now,home,ClawdWords::Event::None,0);
  assert(!p.playing&&!words.talking()&&!strcmp(words.text().line[0],script(p.current).after.first));
  for(int i=0;i<8;i++){
    auto blocked=home;
    bool* flags[]={&blocked.voice,&blocked.preparing,&blocked.rotation,&blocked.game,
                   &blocked.setup,&blocked.operation,&blocked.gesture,&blocked.story};
    *flags[i]=true;
    assert(p.press(++now,42,home,words));
    p.update(now,blocked);assert(!p.playing);
    assert(!p.press(now,42,blocked,words));
    p.update(++now,home);assert(!p.playing);
  }
  printf("Main A: %u moves, %zu unique lines, %u frames, immediate replay, ownership and wrap passed\n",Count,unique.size(),frames);
}
