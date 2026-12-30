"""Run the real network-switching code against a simulated home and hotspot. Needs g++ or clang++."""
import shutil,subprocess,tempfile
from pathlib import Path
D=Path(__file__).resolve().parents[1]/'firmware/AgentCharm';T=Path(tempfile.mkdtemp())
w=open(D/'wireless.h').read();s=open(D/'AgentCharm.ino').read()
task=w[w.index('// Separate atomic NVS'):w.index('bool savePairing')]
menu=s[s.index('// Hold B: choose'):s.index('\nvoid standby(){')]
a=s.index('  if(wireless && (switchNet.load()');b=s.index('  if(wireless)usbWhileLinked();');link=s[a:b]
open(T/'net.cpp','w').write(r'''
#include <atomic>
#include <thread>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <map>
#include <strings.h>
#include <algorithm>
#include <mutex>
using namespace std;typedef unsigned char u8;
const double SPEED=100; auto T0=chrono::steady_clock::now();
uint32_t millis(){return chrono::duration<double,milli>(chrono::steady_clock::now()-T0).count()*SPEED;}
void delay(unsigned ms){this_thread::sleep_for(chrono::duration<double,milli>(ms/SPEED));}
struct Preferences{map<string,int> v;bool bad=false;size_t getBytesLength(const char*){return 0;}size_t getBytes(const char*,void*,size_t){return 0;}size_t putBytes(const char*,const void*,size_t n){return n;}
 bool isKey(const char*){return 0;}bool remove(const char*){return 1;}int putUChar(const char*k,int x){if(bad)return 0;v[k]=x;return 1;}}prefs;
struct Pairing{char ssid[33],password[65],address[16],key[65];}pairing;
atomic<bool> linked{false},parkRadio{false},radioOff{false};bool paired=true;
atomic<bool> homeUp{true},hotUp{true},relayUp{true};
struct IPAddress{void fromString(const char*){}};
enum{WIFI_STA,WIFI_OFF};
struct W{atomic<int> on{0};string log;mutex m;void persistent(bool){}void setAutoReconnect(bool){}bool mode(int){return true;}
 void begin(const char*s,const char*){bool h=!strcmp(s,"home");{lock_guard<mutex>g(m);log+=h?'H':'A';}on=h?(homeUp?1:0):(hotUp?2:0);}
 bool isConnected(){int o=on;return o==1?homeUp.load():o==2?hotUp.load():false;}void disconnect(bool,bool){on=0;}}WiFi;
struct Sock{atomic<bool> up{false};atomic<int> overlap{0};void setPreSharedKey(const char*,const char*){}void setCiphers(const int*){}void setHandshakeTimeout(int){}
 void stop(){up=false;}bool connect(IPAddress,int,int){delay(1500);if(up)overlap++;return up=WiFi.on==1&&homeUp;}bool connectAway(const char*){delay(6000);if(up)overlap++;return up=WiFi.on==2&&hotUp&&relayUp;}
 bool connected(){return up&&WiFi.isConnected();}}wifiSocket;
'''+task+r'''
enum{Idle,Sleep,Listening,Thinking};unsigned face=Idle,sending=0,receiving=0,alertId=0,pages11=0,picUntil=0;bool demo=false,dimmed=false,volumeVisible=false,wireless=false;
uint32_t lastHost=0,lastTick=0;unsigned len=0;bool availableFace(unsigned f){return f==Idle;}string label;int fails=0;
void show(unsigned f,const char*l=""){face=f;label=l;}void fail(const char*){fails++;}
const char*linkName(){if(!wireless||!lastHost||!WiFi.isConnected())return "Offline";return activeAway?"Away":"Home";}
struct Btn{bool rel=0,clk=0;bool wasReleased(){return rel;}bool wasClicked(){return clk;}};
struct Tch{int x=0,y=0;bool c=0;bool wasClicked(){return c;}};
struct D{int size=0,fills=0;string text;void fillScreen(int){fills++;}void setBrightness(int){}void setTextSize(int n){size=n;}void setTextColor(int,int=0){}void drawCenterString(const char*s,int,int){text+=string(s)+"|";}void fillRoundRect(int,int,int,int,int,int){}void fillRect(int,int,int,int,int){}};
struct{Btn BtnA,BtnB;struct{Tch t;Tch&getDetail(){return t;}}Touch;D Display;void update(){}}M5;int origin=-7;
'''+menu+r'''
void serviceLink(){static uint32_t began;
'''+link+r'''
 if(wireless)lastHost=millis();}
void spin(uint32_t ms){uint32_t t=millis();while(millis()-t<ms){serviceLink();serviceNet();delay(20);}}
bool until(const char*n,uint32_t ms){uint32_t t=millis();while(millis()-t<ms){serviceLink();serviceNet();if(!strcmp(linkName(),n))return true;delay(20);}return false;}
void open(){netMenu=true;netUntil=millis()+15000;drawNet();}
void tap(int x,int y){M5.Touch.t={x+origin,y+origin,true};serviceNet();M5.Touch.t.c=false;}
int n=0;void ok(const char*m,bool v){printf("%s %s\n",v?"PASS":"FAIL",m);if(!v)exit(1);n++;}
int main(){setvbuf(stdout,0,_IONBF,0);
 strcpy(pairing.ssid,"home");strcpy(pairing.key,string(64,'b').c_str());strcpy(away.ssid,"phone");strcpy(away.password,"password");strcpy(away.token,string(64,'a').c_str());
 thread(wifiTask,nullptr).detach();
 ok("starts on Home by default",until("Home",20000));
 open();spin(600);ok("menu shows current network",M5.Display.text.find("Now: Home")!=string::npos);
 tap(240,280);ok("pick saved, menu closed",!netMenu&&prefs.v["net12"]==1&&label=="Trying Hotspot"&&M5.Display.size==2);
 ok("switches Home to Hotspot",until("Away",40000));spin(20000);ok("stays on Hotspot with home in range",!strcmp(linkName(),"Away"));
 open();tap(240,170);ok("switches Hotspot to Home",until("Home",40000));
 open();tap(240,170);bool w=wireless;spin(300);ok("picking current network does not drop it",w&&label=="On Home"&&!strcmp(linkName(),"Home"));
 hotUp=false;open();tap(240,280);ok("hotspot off: falls back to Home",until("Home",60000)&&prefs.v["net12"]==1);
 open();tap(240,170);hotUp=true;homeUp=false;ok("home gone: falls back to Hotspot",until("Away",90000));homeUp=true;
 open();tap(240,170);ok("back Home",until("Home",40000));
 open();tap(240,280);spin(5000);open();tap(240,170);ok("change of mind mid-connection ends on Home",until("Home",60000));spin(9000);ok("and stays there",!strcmp(linkName(),"Home"));
 srand(1);for(int i=0;i<40;i++){open();tap(240,rand()%2?280:170);spin(rand()%9000);}open();tap(240,280);until("Away",80000);spin(8000);ok("40 random quick picks, last one wins",!strcmp(linkName(),"Away"));ok("never two sessions at once",wifiSocket.overlap==0);
 open();tap(20,20);ok("tap outside does nothing",netMenu);M5.BtnA.rel=true;serviceNet();M5.BtnA.rel=false;ok("A closes without changing",!netMenu&&prefs.v["net12"]==1&&label=="");
 open();spin(16000);ok("closes itself after 15 s",!netMenu);
 open();alertId=5;int f=M5.Display.fills;serviceNet();ok("alert takes over, not erased",!netMenu&&M5.Display.fills==f);alertId=0;
 open();face=Thinking;serviceNet();ok("incoming speech closes menu",!netMenu);face=Idle;
 prefs.bad=true;open();tap(240,170);ok("save failure: no switch",label=="Save failed"&&!switchNet&&preferAway);prefs.bad=false;
 memset(&away,0,sizeof away);open();tap(240,280);ok("no hotspot saved: cannot be picked",netMenu&&M5.Display.text.find("Not set up")!=string::npos);
 printf("ALL %d PASS\n",n);_Exit(0);}
''')

cxx=shutil.which('g++') or shutil.which('clang++')
subprocess.run([cxx,'-std=c++17','-O1','-pthread','-w',str(T/'net.cpp'),'-o',str(T/'net')],check=True)
subprocess.run([str(T/'net')],check=True,timeout=120)
