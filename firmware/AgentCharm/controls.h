#pragma once
#include <stdint.h>
#include <stdlib.h>

constexpr int defaultVolume=90;
constexpr uint8_t speakerLevel(int percent){return (percent*255+50)/100;}
constexpr int adjustVolume(int percent,int delta){
  int next=percent+delta;
  return next<0 ? 0 : next>100 ? 100 : next;
}

// A contact can trigger at most one action. Only a stationary hold can open the mic.
struct Controls {
  enum Action { None, Tap, Hold, Louder, Softer, QuietOn, QuietOff };
  bool down=false, moved=false, handled=false;
  uint32_t start=0;
  Action update(bool held, int dx, int dy, uint32_t now, bool button=false){
    if(!held) {
      bool tap=down && !handled && !moved;
      down=false;
      return tap ? Tap : None;
    }
    if(!down) {
      start=now;
      down=true;
      moved=handled=false;
    }
    if(handled) return None;
    if(abs(dx)>16 || abs(dy)>16) moved=true;
    if(!button && abs(dx)>=90 && abs(dx)>2*abs(dy)) {
      handled=true;
      return dx<0 ? QuietOn : QuietOff;
    }
    if(abs(dy)>=42 && abs(dy)>abs(dx)) {
      handled=true;
      return dy<0 ? Louder : Softer;
    }
    if(!moved && now-start>=(button?180u:320u)) {
      handled=true;
      return Hold;
    }
    return None;
  }
};
