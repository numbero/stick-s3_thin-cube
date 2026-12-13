#pragma once
#include <math.h>
#include <stdint.h>
#include <algorithm>

namespace Firefly {
// Local coordinates in the story viewport (y=60..169). Times are seconds.
struct Sample { float x,y,hit,jump; };
inline float ease(float v){
  v=std::max(0.f,std::min(1.f,v));return v*v*(3-2*v);
}
inline float blend(float a,float b,float k){return a+(b-a)*k;}
inline const char* words(uint32_t elapsed){
  if(elapsed<6000)return "hello, little light";
  if(elapsed<13600)return (elapsed>=8000&&elapsed<9400)||(elapsed>=11200&&elapsed<12500)?"so close!":"wait for me!";
  return elapsed<16800?"boing!":"see you!";
}
inline Sample sample(float t,uint32_t seed){
  t=std::max(0.f,t);
  const bool flip=seed&1;
  const auto side=[flip](float x){return flip?134-x:x;};
  const float phase=((seed>>1)%128)*.049f;
  if(t<6){
    const float k=ease((t-4.8f)/1.2f);
    const float x=65+41*sinf(1.23f*t+phase)+12*sinf(3.17f*t);
    const float y=11+4*sinf(2.65f*t)+2*sinf(4.2f*t+phase);
    return {side(blend(x,80,k)),blend(y,7,k),0,0};
  }
  if(t<12.2f){
    struct Key {float at,x,y;};
    static constexpr Key keys[]={{6,80,7},{6.94f,103,5},{7.45f,98,16},{7.87f,96,16},
      {8.22f,48,5},{8.7f,18,9},{9.23f,23,7},{9.57f,46,13},{9.86f,30,5},
      {10.64f,41,16},{11.07f,42,16},{11.5f,108,6},{12.2f,116,8}};
    unsigned i=1;
    while(keys[i].at<t)++i;
    const auto &a=keys[i-1],&b=keys[i];
    const float u=(t-a.at)/(b.at-a.at),k=ease(u);
    const float jump=ease(1-std::min(fabsf(t-8.22f),fabsf(t-11.5f))/.36f);
    return {side(blend(a.x,b.x,k)),blend(a.y,b.y,k)-1.5f*sinf(3.14159f*u),0,jump};
  }
  if(t<13.6f){
    const float k=(t-12.2f)/1.4f;
    return {side(blend(116,94,ease(k))+8*sinf(k*3.14159f)),8+17*k*k-17*k*(1-k),0,0};
  }
  // Constant gravity, losing energy at each contact. The last push releases it.
  float age=t-13.6f;
  static constexpr float peaks[]={20,10,5},xs[]={94,80,54,43};
  for(unsigned i=0;i<3;i++){
    const float duration=sqrtf(8*peaks[i]/240);
    if(age<duration){
      const float f=age/duration,hit=expf(-age*15);
      return {side(blend(xs[i],xs[i+1],f)),25-4*peaks[i]*f*(1-f)+hit,hit,0};
    }
    age-=duration;
  }
  const float k=ease((age-.15f)/1.8f);
  return {side(43+80*k),25-19*ease((age-.1f)/.8f)+3*k,expf(-age*14),0};
}
}
