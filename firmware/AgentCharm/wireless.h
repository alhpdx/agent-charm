#pragma once
#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <atomic>
#include <mbedtls/ssl.h>
#ifndef MBEDTLS_SSL_SERVER_NAME_INDICATION
#error DNS relay requires TLS SNI support
#endif

// Provisioning is accepted on the physical USB port only. No secrets in the image.
struct Pairing {
  char ssid[33], password[65], address[16], key[65];
} pairing;

std::atomic<bool> linked{false};
bool paired=false;
std::atomic<bool> parkRadio{false}, radioOff{false};


#include "tunnel.h"
CharmSocket wifiSocket;
// Separate atomic NVS record; v8 pairing and v9 hotspot remain unchanged.
struct AwayProfile {char ssid[33], password[65], token[65];} away{};
static_assert(sizeof(AwayProfile)==163);
std::atomic<bool> activeAway{false};
// Which saved network is tried first. The other one stays as the fallback.
std::atomic<bool> preferAway{false}, switchNet{false};
void loadAway(Preferences &p){
  away={};
  if(p.getBytesLength("away10")==sizeof(away) && p.getBytes("away10",&away,sizeof(away))!=sizeof(away))away={};
}
bool validAway(const AwayProfile &p){
  return p.ssid[0] && !p.ssid[32] && !p.password[64] && strlen(p.password)>=8 && strlen(p.password)<=63 &&
    strcmp(p.ssid,pairing.ssid) && !p.token[64] && strlen(p.token)==64 && strspn(p.token,"0123456789abcdef")==64 && strcasecmp(p.token,pairing.key);
}
bool storeAway(Preferences &prefs,const char *data){
  if(!strcmp(data,"CLEAR"))return !prefs.isKey("away10") || prefs.remove("away10");
  if(strlen(data)!=sizeof(AwayProfile)*2 || strspn(data,"0123456789abcdef")!=sizeof(AwayProfile)*2)return false;
  AwayProfile next{};
  for(size_t i=0;i<sizeof(next);++i){char h[]={data[2*i],data[2*i+1],0}; ((uint8_t*)&next)[i]=strtoul(h,nullptr,16);}
  bool ok=validAway(next) && prefs.putBytes("away10",&next,sizeof(next))==sizeof(next);
  memset(&next,0,sizeof(next));return ok;
}
bool radioWait(uint32_t ms){
  uint32_t start=millis();
  while(!parkRadio.load() && !switchNet.load() && millis()-start<ms)delay(50);
  return !parkRadio.load() && !switchNet.load();
}
void wifiTask(void*) {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  wifiSocket.setPreSharedKey("C152",pairing.key);
  // TLS_PSK_WITH_AES_128_GCM_SHA256, TLS_PSK_WITH_AES_256_GCM_SHA384.
  static const int suites[]={0x00a8,0x00a9,0};
  wifiSocket.setCiphers(suites);
  wifiSocket.setHandshakeTimeout(4);
  const bool haveAway=validAway(away);
  for(;;){
    if(parkRadio.load()){
      wifiSocket.stop(); linked.store(false);
      radioOff.store(WiFi.mode(WIFI_OFF));
      while(parkRadio.load())delay(20);
      radioOff.store(false);
      continue;
    }
    // One join per profile per round. A failed TLS endpoint also falls through.
    switchNet.store(false); // clear first, then read the choice, so a newer pick is never lost
    const int first=haveAway && preferAway.load();
    for(int step=0;step<=(int)haveAway && !parkRadio.load() && !switchNet.load();++step){
      const int alt=step^first;
      WiFi.mode(WIFI_STA);
      WiFi.setAutoReconnect(false);
      WiFi.begin(alt?away.ssid:pairing.ssid,alt?away.password:pairing.password);
      uint32_t start=millis();
      while(!WiFi.isConnected() && millis()-start<9000 && radioWait(100)){}
      IPAddress ip;ip.fromString(pairing.address);
      for(int attempt=0;attempt<(alt?1:2) && WiFi.isConnected() && !parkRadio.load() && !switchNet.load();++attempt){
        if(alt?wifiSocket.connectAway(away.token):wifiSocket.connect(ip,47152,2500)){
          activeAway.store(alt!=0);
          linked.store(true);
          // serviceLink owns the socket until disconnect or standby.
          while(linked.load() && !parkRadio.load())delay(100);
        }else wifiSocket.stop();
        if(!alt && attempt==0)radioWait(800);
      }
      if(!parkRadio.load()){
        WiFi.disconnect(true,false);
        delay(300);
      }
    }
    radioWait(12000);
  }
}

bool savePairing(Preferences &prefs,const char *data) {
  Pairing next{};
  if(strlen(data)!=2*sizeof(next)) return false;
  auto *bytes=(uint8_t*)&next;
  for(unsigned i=0;i<sizeof(next);i++) {
    if(!isxdigit(data[2*i])||!isxdigit(data[2*i+1]))return false;
    char hex[3]={data[2*i],data[2*i+1],0};
    bytes[i]=strtoul(hex,nullptr,16);
  }
  IPAddress ip;
  if(!next.ssid[0] || next.ssid[32] || next.password[64] || next.address[15] ||
     next.key[64] || strlen(next.password)<8 || strspn(next.key,"0123456789abcdef")!=64 ||
     !ip.fromString(next.address))return false;
  return prefs.putBytes("wifi", &next, sizeof(next))==sizeof(next);
}
