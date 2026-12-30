// Agent Charm for the M5Stack StopWatch (C152). The microphone opens only while button A is held.
#include <M5Unified.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <esp_rom_crc.h>
#include "playback.h"
#include "controls.h"
#include "personality.h"
#include <Preferences.h>
#include "wireless.h"
static_assert(BOARD_ID == m5::board_t::board_M5StopWatch);
SET_LOOP_TASK_STACK_SIZE(24576);

Personality personality;
unsigned mood=Calm;
uint32_t sampledAt, motionSamples;
#include "CharmEyes.h"
static_assert(sizeof(strip)>=180*16*sizeof(uint16_t),"eye strip capacity");
CharmEyes::Painter eyesPainter;
bool eyesWake=false,eyesAck=false;
const char* names[]={"idle","blink","listening","thinking","talking","happy","sleep","gentle","curious"};
int origin;
int16_t *audio;
constexpr unsigned maxReply=24000*20, block=800, maxMic=16000*12, chunk=8192;
unsigned face=Idle, samples, turn, sent, sending, received, receiving, expected;
uint32_t since, lastHost, lastByte, report, framesDrawn, misses, errors, lastTick;
bool dimmed=false;
bool demo, canTalk, buttonContact, volumeVisible;
uint32_t volumeAt;
Controls controls;
Preferences prefs;
int volume=defaultVolume;
bool quiet11=true, unsaved11=false;
unsigned pages11=0, index11=0, filled11=0;
uint32_t deadline11;
char text11[32][180]; unsigned hold11[32];
const char *notice="";
bool wireless=false;
int battery=-1;
uint32_t batteryAt;
bool lowBatterySent=false;
char statusLine[24]="";
Print& output(){return wireless ? (Print&)wifiSocket : (Print&)Serial;}
bool ready(){return (wireless ? linked.load() : bool(Serial)) && lastHost && millis()-lastHost<=6500;}
const char *linkName(){
  // ready() requires a fresh HELLO on this session. A joined SSID is not enough.
  if(!ready())return "Offline";
  if(!wireless)return "USB";
  if(parkRadio.load() || !WiFi.isConnected())return "Offline";
  return activeAway.load()?"Away":"Home";
}
void caption(const char *text) {
  if(text==statusLine || !*text)text=(unsaved11 && face==Idle)?"SAVE ERR":"";
  if(face==Listening && !strcmp(text,"Listening"))text="";
  M5.Display.fillRect(origin+116,origin+417,248,32,0);
  if(*text) M5.Display.drawCenterString(text,origin+240,origin+422);
}
void changeVolume(int delta) {
  int next=adjustVolume(volume,delta);
  bool saved=true;
  if(next!=volume) {
    volume=next;
    M5.Speaker.setVolume(speakerLevel(volume));
    saved=prefs.putUChar("vol11",volume)==1;
  }
  char text[24];
  snprintf(text,sizeof(text),saved ? "Volume %d%%" : "%d%% (not saved)",volume);
  caption(text);
  volumeAt=millis();
  volumeVisible=true;
}
void show(unsigned id,const char *label="") {
  eyesWake=id==Idle && face==Sleep && !*label;
  eyesAck=id==Idle && quiet11 && !unsaved11 && !strcmp(label,"Quiet on - text");
  face=id; since=millis(); lastTick=UINT32_MAX;
  if(id!=Sleep || personality.manual)personality.interact(since);
  if(id!=Sleep) personality.manual=false;
  if(*label) volumeVisible=false;
  if(!volumeVisible){if(id==Sleep)statusLine[0]=0;caption(label);}
  notice=label;
  dimmed=face==Sleep;
  M5.Display.setBrightness(dimmed ? 24 : 105);
  if (!sending && (wireless || Serial)) output().printf("FACE %s %s\n",names[id],label);
}
uint32_t alertId=0, buzzAt=0;
void clear11(){pages11=index11=filled11=0;memset(text11,0,sizeof(text11));}
bool mode11(bool want){
  if(!unsaved11 && quiet11==want)return true;
  unsaved11=prefs.putUChar("quiet11",want)==0 || prefs.getUChar("quiet11",2)!=want;
  if(!unsaved11 || want) quiet11=want; // on write failure, never unmute
  return !unsaved11;
}
void draw11(){
  auto &d=M5.Display;
  d.fillScreen(0);d.setBrightness(105);d.setTextSize(2);d.setTextColor(0xfd20,0);
  char header[24];snprintf(header,sizeof(header),"QUIET  %u/%u",index11+1,pages11);
  d.drawCenterString(header,origin+240,origin+63);
  d.setTextColor(0xffff,0);d.setTextSize(3);
  char *next=nullptr;int y=origin+108;
  for(char *row=strtok_r(text11[index11],"|",&next);row && y<=origin+346;row=strtok_r(nullptr,"|",&next)){
    d.drawCenterString(row,origin+240,y);y+=34;
  }
  d.setTextSize(2);d.setTextColor(0xfd20,0);
  d.drawCenterString(index11+1<pages11?"Tap for more":"Tap to close",origin+240,origin+390);
  deadline11=millis()+hold11[index11];
}
void command11(const char *line){
  unsigned id,k,total,ms;int offset=0;
  if(sscanf(line,"Q11 %u %u %u %u %n",&id,&k,&total,&ms,&offset)!=4 || !offset || !turn || id!=turn)return;
  if(!total){
    if(k>1 || ms || line[offset] || filled11 || !mode11(k)){show(Idle,"Mode not saved");return;}
  }else{
    const char *p=line+offset;
    if(!quiet11 || k!=filled11 || k>=total || total>32 || ms<8000 || ms>45000 || !*p || strlen(p)>=180)return;
    unsigned rows=1,col=0;
    for(auto c=p;*c;++c){if(*c=='|'){++rows;col=0;}else if(++col>18)return;}
    if(rows>8)return;
    strcpy(text11[k],p);hold11[k]=ms;filled11++;since=millis();
    if(filled11==total){pages11=total;volumeVisible=false;draw11();}
  }
  output().printf("ACK11 %u %u %u\n",id,k,total);
}

void queueClip(){
  clear11();
  sent=0; sending=samples*2;
  if(!++turn) ++turn;
  uint32_t crc=esp_rom_crc32_le(0,(uint8_t*)audio,sending);
  output().printf("PTT11 %u %u %08x %u\n",turn,sending,(unsigned)crc,(unsigned)quiet11);
}
// Only called from physical USB input. Never dispatch these commands from TLS.

static uint32_t picUntil=0;
extern bool netMenu;
bool buttonDown();
static int picRead(Stream&,bool wirelessPic,uint8_t *p,size_t n){return wirelessPic ? wifiSocket.read(p,n) : Serial.read(p,n);}
static void receivePic(Stream &link,bool wirelessPic,unsigned crc){
 constexpr unsigned total=352*264*2;
 if(pages11||picUntil||volumeVisible||netMenu){link.println("PIC BUSY");return;}
 int side=M5.Display.width();
 if(side!=M5.Display.height()||(side!=468&&side!=466)){link.println("PIC BUSY SIZE");return;}
 auto p=(uint8_t*)ps_malloc(total);
 if(!p){link.println("PIC MEMORY");return;}
 unsigned got=0;uint32_t t=millis();bool disconnected=false,voice=false;
 while(got<total && millis()-t<10000 && !disconnected && !voice){
  if(buttonDown()){voice=true;break;}
  unsigned n=std::min(2048u,total-got);
  link.printf("PIC MORE %u\n",got);
  uint32_t a=millis();unsigned j=0;
  while(j<n && millis()-a<900 && !disconnected && !voice){
   if(buttonDown()){voice=true;break;}
   int k=picRead(link,wirelessPic,p+got+j,n-j);
   if(k>0)j+=k;
   else if(wirelessPic && !wifiSocket.connected()){disconnected=true;break;}
   else delay(1);
  }
  got+=j;if(j!=n && !disconnected && !voice)break;
 }
 unsigned check=esp_rom_crc32_le(0,p,got);
 if(disconnected){memset(p,0,total);free(p);return;}
 if(voice)link.println("PIC VOICE");
 else if(got==total && crc==check){
  M5.Display.setBrightness(105);dimmed=false;
  M5.Display.fillScreen(0);M5.Display.pushImage(origin+64,origin+108,352,264,(uint16_t*)p);M5.Display.waitDisplay();
  picUntil=millis()+300000;
  link.printf("PIC DRAWN %u %08x 352x264\n",got,check);
 }else link.printf("PIC REJECT %u %08x\n",got,check);
 memset(p,0,total);free(p);
}

void usbAway(const char *line){
  if(strncmp(line,"AWY10 ",6))return;
  if(!paired || face!=Idle || sending || receiving || alertId || demo || controls.down){
    Serial.println("AWY10 BUSY");return;
  }
  unsigned picCrc; if(sscanf(line+6,"PIC29 %8x",&picCrc)==1){receivePic(Serial,false,picCrc);return;}
  if(!strcmp(line+6,"CHECK")){Serial.println("AWY10 READY");return;}
  if(!storeAway(prefs,line+6)){Serial.println("AWY10 FAILED");return;}
  Serial.println("AWY10 SAVED"); delay(350); ESP.restart();
}
void usbWhileLinked(){
  static char buf[432]; static unsigned pos=0;
  for(int budget=256;budget && Serial.available();--budget){
    int c=Serial.read();
    if(c=='\n'){
      if(pos<sizeof(buf)){buf[pos]=0;usbAway(buf);}
      memset(buf,0,sizeof(buf));pos=0;
    }else if(pos<sizeof(buf))buf[pos++]=c;
  }
}

void respondToMotion(){
  uint32_t now=millis();
  if(controls.down || volumeVisible || *notice || (face!=Idle && face!=Sleep) || personality.manual)return;
  if(M5.Imu.isEnabled() && now-sampledAt>=40){
    sampledAt=now;
    float x,y,z;
    if(M5.Imu.getAccel(&x,&y,&z)){
      ++motionSamples;
      auto motion=personality.sample(x,y,z,now);
      if(motion==Personality::Pickup)show(Happy);
      if(motion==Personality::Tilt)show(Curious);
    }
  }
  if(face==Idle && personality.sleepy(now))show(Sleep);
}
void fail(const char *why) {
  clear11();
  if(sending)memset(audio,0,sending);
  sending=receiving=0;
  
  M5.Speaker.end();
  M5.Mic.end();
  show(Idle,why);
}
void startMic() {
  if(sending || receiving)return;
  
  if(!ready()){show(Idle,"Connect to Mac");return;}
  M5.Speaker.end();
  if(!M5.Mic.begin()){fail("Mic unavailable");return;}
  samples=0;
  show(Listening,"Listening");
}
void capture(bool held) {
  if((!wireless && !Serial) || millis()-since>13500){fail("Try again");return;}
  if(held && samples<maxMic) {
    while(M5.Mic.isRecording()<2 && samples<maxMic) {
      if(!M5.Mic.record(audio+samples,block,16000)){fail("Mic error");return;}
      samples+=block;
    }
  } else if(!M5.Mic.isRecording()) {
    M5.Mic.end();
    if(samples<6400){show(Idle,"Hold to talk");return;}
    show(Thinking);
    queueClip();
  }
}
void play() {
  receiving=0;
  if(esp_rom_crc32_le(0,(uint8_t*)audio,received)!=expected){fail("Link retry");return;}
  M5.Mic.end();
  if(quiet11){fail("Quiet - no audio");return;}
  if(!M5.Speaker.begin()){fail("Speaker error");return;}
  M5.Speaker.setVolume(speakerLevel(volume));
  if(!M5.Speaker.playRaw(audio,received/2,24000,false,1,0)){fail("Speaker error");return;}
  show(Talking);
}
void command(const char *line) {
  unsigned id,n,crc,tone=Joy;
  if(!strcmp(line,"HELLO")) {
    lastHost=millis();
    if (!sending) output().printf("READY C152 v3 %s v7 %s %d\n",alertId?"alert":names[face],wireless?"wifi":"usb",battery);
  } else if(wireless && !strncmp(line,"PICW ",5)) {
    if(!paired || face!=Idle || sending || receiving || alertId || demo || controls.down){output().println("PIC BUSY");return;}
    unsigned picCrc;
    if(sscanf(line+5,"%8x",&picCrc)==1)receivePic(wifiSocket,true,picCrc);
    else output().println("PIC REJECT 0 00000000");
  } else if(alertId || pages11){
    return;
  } else if(!wireless && !strncmp(line,"AWY10 ",6)){usbAway(line);

  } else if(!demo && !controls.down && !personality.manual &&
            (face==Idle || face==Sleep) && sscanf(line,"ALERT %u",&id)==1 && id){
    auto text=strchr(line+6,' ');
    if(text && text[1] && strlen(text+1)<=72)notification(id,text+1);
  } else if(!wireless && !strncmp(line,"PAIR ",5) && face==Idle && !sending) {
    if(savePairing(prefs,line+5)) {
      Serial.println("PAIRED");
      delay(300);
      ESP.restart();
    } else Serial.println("PAIR FAILED");
  } else if(!wireless && !strcmp(line,"UNPAIR") && face==Idle && !sending) {
    if(prefs.isKey("away10") && !prefs.remove("away10"))return;
    if(prefs.remove("wifi")){Serial.println("UNPAIRED");delay(300);ESP.restart();}
  } else if(!strcmp(line,"DEMO") && face==Idle && !sending) {
    demo=true; show(Idle);
  } else if(!demo && !sending && !receiving && face==Thinking && !strncmp(line,"Q11 ",4)) {
    command11(line);
  } else if(!demo && !sending && sscanf(line,"SAY %u %u %x %u",&id,&n,&crc,&tone)>=3 &&
            ((face==Thinking && turn==id) || (face==Idle && id==0)) &&
            n>=2 && !(n&1) && n<=maxReply*2) {
    if(quiet11){show(Idle,"Quiet - no audio");return;}
    if(face==Idle){show(Thinking);}
    mood=tone<=Wonder?tone:Calm;
    receiving=n; received=0; expected=crc; lastByte=millis();
    output().println("MORE 0");
  } else if(!demo && face==Thinking && !sending && sscanf(line,"FAIL %u",&id)==1 && id==turn) {
    show(Idle,"Try again");
  }
}
unsigned len=0;
void serviceLink() {
  static char line[432];

  static uint32_t began;
  if(wireless && (switchNet.load() || !wifiSocket.connected() || !WiFi.isConnected() ||
      ((availableFace(face) || face==Sleep) && millis()-(lastHost?lastHost:began)>10000))) {
    wifiSocket.stop();
    wireless=false;
    linked.store(false);
    lastHost=len=0;
    if(face==Listening || face==Thinking || sending || receiving)fail("Disconnected");

  }
  if(!wireless && linked.load() && !sending && !receiving && (availableFace(face) || face==Sleep)) {
    wireless=true;
    lastHost=len=0;
    began=millis();
  }
  if(wireless)usbWhileLinked();
  Stream &input=wireless ? (Stream&)wifiSocket : (Stream&)Serial;
  if(sending) {
    size_t bytes=std::min(4096u,sending-sent);
    if(output().write(((uint8_t*)audio)+sent,bytes)!=bytes){fail("Link retry");return;}
    sent+=bytes;
    if(sent==sending){memset(audio,0,sending);sending=0;}
    return;
  }
  if(receiving) {
    if(millis()-lastByte>3000){fail("Link timeout");return;}
    unsigned toRead=std::min(receiving-received,chunk-received%chunk);
    int n=wireless ? wifiSocket.read(((uint8_t*)audio)+received,toRead) : (int)Serial.read(((uint8_t*)audio)+received,toRead);
    if(n<0)return;
    if(n) {
      lastByte=millis();
      received+=n;
      if(received==receiving) play();
      else if(received%chunk==0) output().printf("MORE %u\n",received);
    }
    return;
  }
  for(int i=0;i<400 && input.available();i++){
    int ch=input.read();
    if(ch=='\n'){line[len]=0; len=0; command(line); memset(line,0,sizeof(line)); break;}
    if(ch>=32 && ch<=126 && len<sizeof(line)-1) line[len++]=ch;
    else len=0;
  }
}

void setup() {
  Serial.setRxBufferSize(16384);
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  auto cfg=M5.config();
  cfg.internal_imu=true;
  cfg.internal_rtc=cfg.output_power=false;
  cfg.external_display_value=0;
  M5.begin(cfg);
  M5.BtnB.setHoldThresh(1200);
  M5.Speaker.end();
  if(prefs.begin("agent-charm",false)) {
    if(prefs.getBool("wake",false)) prefs.putBool("wake",false);
    quiet11=prefs.getUChar("quiet11",0)!=0;
    int saved=prefs.getUChar("vol11",prefs.getUChar("volume",defaultVolume));
    if(saved<=100) volume=saved;
  }
  M5.Speaker.setVolume(speakerLevel(volume));
  M5.Mic.end(); // initialize only on a physical hold

  int side=M5.Display.width();
  origin=(side-480)/2;
  M5.Display.setSwapBytes(false);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(0xFD20,0);
  M5.Display.fillScreen(0);
  audio=(int16_t*)ps_malloc(maxReply*2);

  if(!audio || side!=M5.Display.height() || (side!=468 && side!=466)) {
    while(true){Serial.println("CHARM init failed");delay(1000);}
  }
  if(prefs.getBytesLength("wifi")==sizeof(pairing) && prefs.getBytes("wifi",&pairing,sizeof(pairing))==sizeof(pairing)) {
    loadAway(prefs);
    preferAway.store(prefs.getUChar("net12",0)==1);
    paired=xTaskCreatePinnedToCore(wifiTask,"watchWifi",18432,nullptr,1,nullptr,0)==pdPASS;
  }
  battery=M5.Power.getBatteryLevel();
  show(Idle); eyesWake=true;
  report=millis();
}

uint32_t sleptMs=0;
bool buttonDown(){return !gpio_get_level(GPIO_NUM_1) || !gpio_get_level(GPIO_NUM_2);}

static bool servicePicHold(){
 if(!picUntil)return false;
 // Real voice/page/alert activity aborts photo mode without redrawing over it.
 if(face!=Idle || alertId || sending || receiving){picUntil=0;lastTick=UINT32_MAX;return false;}
 M5.update();
 auto &touch=M5.Touch.getDetail();
 bool dismiss=M5.Touch.getCount() || buttonDown() || touch.wasClicked() || M5.BtnA.wasClicked() || M5.BtnB.wasClicked();
 if(int32_t(millis()-picUntil)<0 && !dismiss){delay(2);return true;}
 // A dismissing hold is consumed through physical release; it cannot become PTT.
 while(buttonDown() || M5.Touch.getCount()){
  serviceLink();
  M5.update();
  delay(5);
 }
 picUntil=0;M5.Display.fillScreen(0);show(Idle);lastTick=UINT32_MAX;
 return true; // never enter normal controls/voice handling on the dismissal iteration
}

// Hold B: choose which saved network the charm tries first. Tap a choice; A or B closes.
bool netMenu=false; uint32_t netUntil=0; const char *netShown="";
bool netFree(){return paired && !sending && !receiving && !alertId && !demo && !pages11 && !picUntil;}
const char *netNow(){const char *n=linkName();return strcmp(n,"Away")?n:"Hotspot";}
void drawNet(){
  auto &d=M5.Display;const bool have=validAway(away);
  d.fillScreen(0);d.setBrightness(105);dimmed=false;
  d.setTextSize(3);d.setTextColor(0xffff,0);d.drawCenterString("Wi-Fi",origin+240,origin+70);
  for(int i=0;i<2;++i){
    const bool on=(have && preferAway.load())==(i==1),dead=i==1 && !have;const int y=origin+(i?238:134);
    d.fillRoundRect(origin+90,y,300,84,24,on?0xfd20:0x2104);
    d.setTextColor(on?0x0000:dead?0x8410:0xffff,on?0xfd20:0x2104);
    d.drawCenterString(i?(have?"Hotspot":"Not set up"):"Home",origin+240,y+30);
  }
  d.setTextSize(2);d.setTextColor(0xfd20,0);netShown="";
}
void closeNet(const char *label){
  netMenu=false;auto &d=M5.Display;d.setTextSize(2);d.setTextColor(0xfd20,0);d.fillScreen(0);show(Idle,label);
}
void pickNet(bool hotspot){
  if(hotspot && !validAway(away)){netUntil=millis()+15000;return;}
  if(prefs.putUChar("net12",hotspot)!=1){closeNet("Save failed");return;}
  preferAway.store(hotspot);
  if(linked.load() && activeAway.load()==hotspot){closeNet(hotspot?"On Hotspot":"On Home");return;}
  switchNet.store(true); // serviceLink closes the session; wifiTask starts a new round
  closeNet(hotspot?"Trying Hotspot":"Trying Home");
}
bool serviceNet(){
  if(!netMenu)return false;
  if(face!=Idle || !netFree()){ // speech, a photo or an alert takes over
    netMenu=false;M5.Display.setTextSize(2);
    if(!alertId && !picUntil && !pages11){M5.Display.setTextColor(0xfd20,0);M5.Display.fillScreen(0);}
    lastTick=UINT32_MAX;return false;
  }
  M5.update();
  auto &t=M5.Touch.getDetail();
  if(t.wasClicked()){
    const int x=t.x-origin,y=t.y-origin;
    if(x>=80 && x<=400 && y>=124 && y<228){pickNet(false);return true;}
    if(x>=80 && x<=400 && y>=228 && y<332){pickNet(true);return true;}
  }
  if(M5.BtnA.wasReleased() || M5.BtnB.wasClicked() || int32_t(millis()-netUntil)>=0){closeNet("");return true;}
  const char *n=netNow();
  if(strcmp(n,netShown)){
    netShown=n;char s[24];snprintf(s,sizeof(s),"Now: %s",n);
    M5.Display.fillRect(origin+100,origin+350,280,24,0);M5.Display.drawCenterString(s,origin+240,origin+352);
  }
  delay(5);return true;
}

void standby(){
  
  bool interrupted=false;
  uint32_t start=millis();
  parkRadio.store(true);
  while(paired && !radioOff.load() && millis()-start<9000){
    interrupted |= buttonDown();
    delay(10);
  }
  wireless=false;
  lastHost=len=0;
  if((!paired || radioOff.load()) && !interrupted && !buttonDown() &&
     gpio_wakeup_enable(GPIO_NUM_1,GPIO_INTR_LOW_LEVEL)==ESP_OK &&
     gpio_wakeup_enable(GPIO_NUM_2,GPIO_INTR_LOW_LEVEL)==ESP_OK &&
     esp_sleep_enable_gpio_wakeup()==ESP_OK){
    M5.Display.sleep();
    if(Serial){Serial.println("CHARM standby fw=11");delay(50);}
    start=millis();
    esp_err_t result=esp_light_sleep_start();
    sleptMs=result==ESP_OK ? millis()-start : 0;
    M5.Display.wakeup();
  }
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
  gpio_wakeup_disable(GPIO_NUM_1);
  gpio_wakeup_disable(GPIO_NUM_2);
  parkRadio.store(false);
  dimmed=false;
  M5.Display.setBrightness(105);
  if(alertId){since=millis();personality.interact(since);}
  else {show(Idle);eyesWake=true;}
  framesDrawn=misses=errors=0;
  report=millis();
  batteryAt=report-30000;
  // Consume the waking press so it cannot record or trigger a gesture.
  while(buttonDown() && millis()-report<3000)delay(5);
  delay(25);
  M5.update();
}

void loop(){
  serviceLink();
  if(servicePicHold())return;
  if(serviceNet())return;
  if(millis()-batteryAt>=30000){battery=M5.Power.getBatteryLevel();batteryAt=millis();}
  if(buzzAt && millis()-buzzAt>250){M5.Power.setVibration(0);buzzAt=0;}
  if(pages11){
    M5.update();
    if(M5.Touch.getDetail().wasClicked() || M5.BtnA.wasClicked() || M5.BtnB.wasClicked() || int32_t(millis()-deadline11)>=0){
      if(++index11<pages11)draw11();
      else {clear11();M5.Display.fillScreen(0);show(Idle);eyesAck=quiet11 && !unsaved11;}
    }
    delay(5);return;
  }
  if(alertId){
    M5.update();
    if(M5.Touch.getDetail().wasClicked() || M5.BtnA.wasClicked() || M5.BtnB.wasClicked()){
      if(ready() && alertId!=UINT32_MAX)output().printf("DISMISS %u\n",alertId);
      alertId=0;
      M5.Display.fillScreen(0);
      show(Idle);
    }else if(personality.standby(millis()) && !buttonDown() && !M5.Touch.getCount()) standby();
    else if(!dimmed && personality.dim(millis())){dimmed=true;M5.Display.setBrightness(24);}
    delay(5);return;
  }
  if(battery>=22)lowBatterySent=false;
  if(!lowBatterySent && battery>=0 && battery<=15 && !personality.manual &&
     !controls.down && (face==Idle || face==Sleep)){
    lowBatterySent=true;
    notification(UINT32_MAX,"Low battery. Please charge me.");
    return;
  }
  if((face==Idle || face==Sleep) && !volumeVisible && !*notice){
    char text[24];
    if(face==Sleep)snprintf(text,sizeof(text),"%s","");
    else if(battery>=0 && battery<=100) snprintf(text,sizeof(text),"%s %d%%",linkName(),battery);
    else snprintf(text,sizeof(text),"%s",linkName());
    if(face==Idle){char hint[24];snprintf(hint,sizeof(hint),"%s %.11s",unsaved11?"SAVE ERR":quiet11?"QUIET":volume?"VOICE":"MUTED",text);strcpy(text,hint);}
    if(strcmp(statusLine,text)){strcpy(statusLine,text);caption(statusLine);}
  }
  M5.update();
  if(!demo) {
    bool button=M5.BtnA.isPressed();
    auto &touch=M5.Touch.getDetail();
    bool finger=M5.Touch.getCount() && touch.isPressed();
    if(!controls.down) {
      buttonContact=button;
      canTalk=availableFace(face);
    }
    bool held=buttonContact ? button : finger;
    if(held) personality.interact(millis());
    auto action=controls.update(held, finger && !buttonContact ? touch.distanceX():0,
                                finger && !buttonContact ? touch.distanceY():0, millis(),buttonContact);
    if((action==Controls::QuietOn || action==Controls::QuietOff) && !buttonContact && canTalk && availableFace(face)){
      mode11(action==Controls::QuietOn);
      show(Idle,unsaved11?"Save failed":quiet11?"Quiet on - text":"Quiet off - voice");
    } else if(action==Controls::Louder || action==Controls::Softer) {
      changeVolume(action==Controls::Louder ? 10 : -10);
    } else if(action==Controls::Tap) {
      if(face==Sleep) show(Idle);
      else if(face==Talking){M5.Speaker.stop();M5.Speaker.end();show(Idle);}
      else if(canTalk && availableFace(face)){show(Happy);if(!volumeVisible)caption(unsaved11?"SAVE ERR":quiet11?"QUIET":volume?"VOICE":"MUTED");}
    } else if(action==Controls::Hold && buttonContact && button && canTalk && availableFace(face)) {
      startMic();
    }
    if(M5.BtnB.isPressed()) personality.interact(millis());

    if(M5.BtnB.wasHold() && !controls.down && (availableFace(face) || face==Sleep) && netFree()){
      show(Idle);volumeVisible=false;netMenu=true;netUntil=millis()+15000;drawNet();return;
    }
    if(M5.BtnB.wasClicked() && (availableFace(face) || face==Sleep)){
      
      personality.manual=face!=Sleep;
      show(face==Sleep?Idle:Sleep);
    }
    if(face==Listening) capture(held);
    if(volumeVisible && millis()-volumeAt>=1400){volumeVisible=false;caption(notice);}
    if(face==Talking && millis()-since>150 && !M5.Speaker.isPlaying()){
      M5.Speaker.end(); show(reaction(mood));
    }
    if(face==Thinking && millis()-since>45000 && !sending && !receiving){clear11();show(Idle,"Try again");}
    if(face!=Idle && availableFace(face) && millis()-since>=reactionTime(face)) show(Idle);
    if(face==Idle && *notice && millis()-since>=2400) show(Idle);
    respondToMotion();

  }
  uint32_t now=millis(),tick=(uint64_t)(now-since)*30/1000;
  bool resting=!demo && (face==Idle || face==Sleep) && !controls.down && !M5.BtnB.isPressed()
    && !sending && !receiving;
  if(resting && personality.standby(now)){standby();return;}
  bool dim=resting && (personality.manual || personality.dim(now));
  if(dim!=dimmed){dimmed=dim;M5.Display.setBrightness(dim ? 24 : 105);}
  unsigned clip=animation(face);
  unsigned count=clipStart[clip+1]-clipStart[clip];
  if(demo && tick>=count){
    if(face==Sleep){demo=false;show(Idle);Serial.println("DEMO DONE");}
    else show(face+1);
    return;
  }
  // Eyes only. No input pulses, timer writes, or backfilling skipped animation.
  if(tick!=lastTick && (!dimmed || lastTick==UINT32_MAX || tick-lastTick>=6)){
    using namespace CharmEyes;
    bool firstEyeFrame=lastTick==UINT32_MAX;
    if(!dimmed && !firstEyeFrame && tick-lastTick<6)misses+=tick-lastTick-1;
    lastTick=tick;
    uint32_t elapsed=now-since;
    Scene scene=Rest;
    if(face==Sleep)scene=Doze;
    else if(face==Talking)scene=Speak;
    else if(face==Thinking)scene=Ponder;
    else if(face==Listening)scene=Listen;
    else if(face==Happy)scene=Grin;
    else if(face==Gentle)scene=Soft;
    else if(face==Curious)scene=Inspect;
    else if(face!=Idle)scene=BlinkBeat;
    else {
      if(dimmed || unsaved11 || volumeVisible || sending || receiving || controls.down)elapsed=0;
      else if(eyesAck && elapsed<700)scene=Nod;
      else if(*notice)elapsed=0;
      else if(eyesWake && elapsed<1400)scene=Wake;
    }
    CharmEyes::Tone feel=mood==Joy?Glad:mood==Care?Kind:mood==Wonder?Intrigued:Plain;
    if(!pages11 && !alertId && eyesPainter.draw(M5.Display,origin,strip,pose(scene,elapsed,feel),firstEyeFrame)) ++framesDrawn;
  }
  now=millis();
  if(!sending && now-report>=5000) {
    if(Serial) Serial.printf("CHARM uptime=%lu face=%s fps=%.2f drawn=%u skipped=%u errors=%u free=%u mic=%d speaker=%d volume=%d level=%u link=%s bat=%d paired=%d wifi=%d imu=%u samples=%u wake=%d monitor=%d fw=11 dim=%d slept_ms=%lu v11 eyes=1 pic29=4 net=1\n",
      (unsigned long)now,names[face],framesDrawn*1000.0/(now-report),(unsigned)framesDrawn,(unsigned)misses,(unsigned)errors,
      ESP.getFreePsram(),M5.Mic.isEnabled(),M5.Speaker.isEnabled(),volume,(unsigned)M5.Speaker.getVolume(),linkName(),battery,paired,paired?(int)WiFi.status():-1,(unsigned)M5.Imu.getType(),(unsigned)motionSamples,0,0,dimmed,(unsigned long)sleptMs);
    framesDrawn=misses=errors=0; report=now;
  }
  delay(1);
}
void notification(unsigned id,const char *text){
  alertId=id;
  show(Idle);
  auto &d=M5.Display;
  d.fillScreen(0);
  d.setTextSize(2);
  d.drawCenterString("A G E N T",origin+240,origin+78);
  d.fillRoundRect(origin+206,origin+110,68,4,2,0xfd20);
  d.setTextColor(0xffff,0);
  d.setTextSize(3);
  int y=origin+143;
  while(*text && y<=origin+323){
    int n=std::min(18,(int)strlen(text));
    if(text[n] && text[n]!=' '){
      int j=n;
      while(j>0 && text[j]!=' ')--j;
      if(j)n=j;
    }
    char row[19]={};
    memcpy(row,text,n);
    d.drawCenterString(row,origin+240,y);
    y+=34; text+=n;
    while(*text==' ')++text;
  }
  d.setTextSize(2);
  d.setTextColor(0xfd20,0);
  d.drawCenterString("Tap to dismiss",origin+240,origin+375);
  M5.Power.setVibration(125);
  buzzAt=millis();
}
