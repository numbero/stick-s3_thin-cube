#include "../src/connection_hint.h"
#include "../src/button_gestures.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <initializer_list>
int main(){
  using Action=ButtonGestures::Action;
  ButtonGestures hold;
  const uint32_t start=UINT32_MAX-300;
  hold.update(start,false,true,false,true,true);
  assert(!hold.switchProgressMs(start+539));
  assert(hold.switchProgressMs(start+540)==540);
  assert(hold.switchProgressMs(start+2999)==2999);
  assert(hold.update(start+2999,false,false,false,true,true)==Action::None);
  assert(!hold.switchProgressMs(start+3000));
  hold.update(4000,false,true,false,true,true);
  hold.update(7000,false,true,false,true,true);
  assert(hold.switchProgressMs(7100)==3000);
  assert(hold.update(7200,false,false,false,true,true)==Action::Switch);
  assert(!hold.switchProgressMs(7200));
  hold.update(8000,false,true,false,true,true);
  hold.update(9000,true,true,false,true,true);
  assert(!hold.switchProgressMs(9000));
  hold.update(9100,false,true,false,true,true);
  assert(!hold.switchProgressMs(11500));
  hold={};
  hold.update(0,false,true,false,true,true,true);
  assert(!hold.switchProgressMs(1500));
  hold.update(1600,false,true,false,true,true,false);
  assert(!hold.switchProgressMs(3500));
  hold.update(3600,false,true,false,false,false);
  assert(!hold.switchProgressMs(4700));
  for(const auto current:{TransportMode::WiFi,TransportMode::BLE}){
    ButtonGestures combo;combo.update(0,true,true,false,true,true);combo.update(3000,true,true,false,true,true);
    assert(combo.comboReady);
    assert(connectionHintMode(current,combo.switchReady&&!combo.comboReady,false,current)==current);
    assert(combo.update(3001,false,false,false,true,true)==ButtonGestures::Action::Pair);
    assert(connectionHintMode(current,false,false,current)==current);
    ButtonGestures single;single.update(0,false,true,false,true,true);single.update(3000,false,true,false,true,true);
    const auto target=current==TransportMode::BLE?TransportMode::WiFi:TransportMode::BLE;
    assert(connectionHintMode(current,single.switchReady,false,current)==target);
    assert(connectionHintMode(current,false,true,target)==target);
  }
  assert(!strcmp(connectionHintLabel(TransportMode::BLE),"BLUETOOTH"));
  assert(!strcmp(connectionHintLabel(TransportMode::WiFi),"WI-FI"));
  puts("re-pair and transport switch hint modes passed");
}
