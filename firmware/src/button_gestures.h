#pragma once
#include <stdint.h>

struct ButtonGestures {
  static constexpr uint32_t SwitchMs=3000;
  static constexpr uint32_t PreviewMs=540;
  enum class Action { None, Mute, Switch, Pair };
  bool previousB=false, combo=false, comboReady=false, comboReleased=false, pairAllowed=false, blocked=false;
  bool suppressA=false, switchReady=false;
  bool wasWalkie=false, consumedB=false;
  uint32_t bSince=0, bothSince=0;
  // Only the owner of a single-B press may preview a transport change.
  uint32_t switchProgressMs(uint32_t now) const {
    if(!previousB||blocked||combo||wasWalkie||consumedB)return 0;
    if(switchReady)return SwitchMs;
    const uint32_t elapsed=now-bSince;
    if(elapsed<PreviewMs)return 0;
    return elapsed<SwitchMs?elapsed:SwitchMs-1;
  }
  Action update(uint32_t now,bool a,bool b,bool bClicked,bool enabled,bool canPair,bool walkie=false) {
    suppressA=b||combo||blocked||previousB;
    if(!enabled){blocked=a||b;combo=comboReady=switchReady=false;previousB=b;wasWalkie=false;consumedB=b;return Action::None;}
    // The whole press belongs to its context, including the terminal click.
    // On exit, never reinterpret a held shortcut as mute/mode-switch/pairing.
    if(walkie||wasWalkie||consumedB){
      wasWalkie=walkie;consumedB=b;previousB=b;
      combo=comboReady=comboReleased=switchReady=blocked=false;
      suppressA=false;return Action::None;
    }
    if(blocked){blocked=a||b;previousB=b;return Action::None;}
    if(b&&!previousB){bSince=now;switchReady=false;}
    if(a&&b&&!combo){combo=true;bothSince=now;pairAllowed=canPair;comboReady=false;comboReleased=false;switchReady=false;}
    if(combo){
      if(!comboReleased&&uint32_t(now-bothSince)>=3000)comboReady=true;
      // Once either button releases, the simultaneous hold cannot grow further.
      if(!a||!b)comboReleased=true;
      pairAllowed=pairAllowed&&canPair;
      if(!a&&!b){const bool fire=comboReady&&pairAllowed;combo=false;comboReady=false;previousB=false;return fire?Action::Pair:Action::None;}
      previousB=b;return Action::None;
    }
    if(b&&uint32_t(now-bSince)>=SwitchMs)switchReady=true;
    const bool released=previousB&&!b;previousB=b;
    if(released){const bool fire=switchReady||uint32_t(now-bSince)>=SwitchMs;switchReady=false;return fire?Action::Switch:(bClicked?Action::Mute:Action::None);}
    return Action::None;
  }
};
