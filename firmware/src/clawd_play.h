#pragma once
#include "clawd_words_policy.h"

namespace ClawdPlay {
enum class Move : uint8_t { Bounce, Wink, Shuffle, Sneeze, Float, Hide, Bow, Stretch, Heart, Spin, Count };
constexpr unsigned Count=unsigned(Move::Count);
constexpr uint32_t Duration=ClawdWords::Policy::EntryMs+ClawdWords::Policy::TalkMs;
struct Script {
  const char* mood;
  ClawdWords::Lines say[2],after;
};
inline const Script& script(Move move){
  static constexpr Script scripts[]={
    {"bouncy",{{"I can fly!","For a bit."},{"Did you see that?","Both pixels up!"}},{"Gravity called.","I'm back."}},
    {"sneaky",{{"Psst. You and me.","Secret handshake?"},{"Did I wink?","Check the replay."}},{"One eye knows.","One was closed."}},
    {"dancing",{{"Four left feet.","Still got rhythm!"},{"Tap tap tap.","Your turn!"}},{"My feet voted","for an encore."}},
    {"ticklish",{{"Ah... ah...","PIXELCHOO!"},{"Dust bunny!","In my nose!"}},{"Bless my bits.","All eight of them."}},
    {"floating",{{"I forgot how","heavy I am."},{"No floor today.","Just vibes."}},{"Soft landing.","Ten out of ten."}},
    {"shy",{{"Can't see me.","I'm too tiny."},{"Oh! A visitor!","Hide the crumbs!"}},{"Is it safe","to peek yet?"}},
    {"fancy",{{"Your Majesty!","I bow to the tap."},{"Thank you!","What a crowd!"}},{"I rehearsed that","in my sleep."}},
    {"stretching",{{"Just one more","pixel taller..."},{"Big stretch!","Tiny legs."}},{"Still the same","height. Huh."}},
    {"happy",{{"I made you this.","Keep it!"},{"Your tap felt","like a hug."}},{"A little warmth","fits in here."}},
    {"dizzy",{{"Which way is up?","Asking for a foot."},{"One tiny turn.","What could go..."}},{"Found the floor.","We're good."}}
  };
  static_assert(sizeof(scripts)/sizeof(*scripts)==Count,"Every move needs its own lines");
  return scripts[unsigned(move)];
}

// Sample without replacement. The first move of a new round cannot repeat
// the previous one. Each move alternates its two lines after a random debut.
struct Player {
  static_assert(Count<16,"Expand the move bitsets");
  static constexpr unsigned All=(1u<<Count)-1;
  uint16_t remaining=0,seen=0,variants=0;
  Move current=Move::Count;
  uint32_t started=0;
  bool playing=false;
  uint32_t elapsed(uint32_t now)const{return petStateElapsed(now,started);}
  void update(uint32_t now,const ClawdWords::Gate& gate){
    if(!gate.allowed()||elapsed(now)>=Duration)playing=false;
  }
  bool press(uint32_t now,uint32_t random,const ClawdWords::Gate& gate,ClawdWords::Policy& words){
    if(!gate.allowed())return false;
    if(!remaining)remaining=All;
    unsigned pool=remaining;
    if(pool==All&&current!=Move::Count)pool&=~(1u<<unsigned(current));
    unsigned ticket=random%__builtin_popcount(pool);
    while(ticket){pool&=pool-1;--ticket;}
    const unsigned index=__builtin_ctz(pool),bit=1u<<index;
    remaining&=~bit;
    if(seen&bit)variants^=bit;
    else if(random>>31)variants|=bit;
    seen|=bit;
    current=Move(index);started=now;
    const auto& lines=script(current);
    // A deliberate press replaces the previous bubble even during ambient cooldown.
    playing=words.say(lines.say[(variants&bit)!=0],lines.after,now,gate,true);
    return playing;
  }
};
}
