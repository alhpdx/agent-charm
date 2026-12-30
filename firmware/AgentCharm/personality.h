#pragma once
#include <stdint.h>
#include <cmath>

enum Face { Idle, Blink, Listening, Thinking, Talking, Happy, Sleep, Gentle, Curious };
enum Mood { Calm, Joy, Care, Wonder };
constexpr unsigned reaction(unsigned mood) {
  return mood==Joy?Happy:mood==Care?Gentle:mood==Wonder?Curious:Idle;
}
constexpr bool availableFace(unsigned face) {
  return face==Idle || face==Happy || face==Gentle || face==Curious;
}
constexpr unsigned animation(unsigned face) {
  return face==Gentle?Blink:face==Curious?Thinking:face;
}
constexpr unsigned reactionTime(unsigned face) {
  return face==Curious?1800:1200;
}

struct Personality {
  enum Motion { Still, Pickup, Tilt };
  static constexpr uint32_t sleepAfter=90000;
  uint32_t activeAt=0, restAt=0, reactedAt=0;
  bool manual=false, initial=true;
  float bx=0,by=0,bz=0;
  uint8_t lift=0,lean=0;
  void interact(uint32_t now) {
    activeAt=restAt=now;
    initial=true;
    lift=lean=0;
  }
  bool dim(uint32_t now) const {return now-activeAt>=30000;}
  bool standby(uint32_t now) const {return now-activeAt>=120000;}
  bool sleepy(uint32_t now) const {return now-activeAt>=sleepAfter;}

  // Sample at 25 Hz. Use a settled gravity vector so any resting angle works.
  Motion sample(float x,float y,float z,uint32_t now) {
    float g2=x*x+y*y+z*z;
    if(!(g2>0.02f && g2<16.f))return Still;
    if(initial){
      bx=x; by=y; bz=z; restAt=now; initial=false;
      return Still;
    }
    float dx=x-bx,dy=y-by,dz=z-bz;
    float change=dx*dx+dy*dy+dz*dz;
    bool moving=g2<.75f || g2>1.28f;
    bool tilted=change>.18f;
    if(change>.012f || moving)activeAt=now;
    if(now-restAt<800 || now-reactedAt<4000) {
      bx=x;by=y;bz=z;
      return Still;
    }
    lift=moving?lift+1:0;
    lean=tilted?lean+1:0;
    if(lift>=2 || lean>=5){
      Motion result=lift>=2?Pickup:Tilt;
      reactedAt=now;
      interact(now);
      return result;
    }
    // Follow slow sensor drift, but preserve the reference during an intentional tilt.
    if(!tilted && !moving){bx+=dx*.025f;by+=dy*.025f;bz+=dz*.025f;}
    return Still;
  }
};
