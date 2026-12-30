#pragma once
#include "roots.h"
#include <esp_random.h>
#include <psa/crypto.h>
#include <mbedtls/base64.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/version.h>
#include <lwip/sockets.h>
#include <lwip/dns.h>
#include <lwip/tcpip.h>
#include <time.h>
#include "ws.h"
#include "config.h"
static constexpr char endpoint[]=CHARM_RELAY_HOST;
// One pending A lookup at most. The callback never holds a stack pointer.
namespace CharmDNS {
static std::atomic<int> phase{0};static uint32_t address;
static void done(const char*,const ip_addr_t *a,void*){
  address=a && IP_IS_V4(a)?ip4_addr_get_u32(ip_2_ip4(a)):0;phase.store(2);
}
static void start(void*){
  ip_addr_t a;err_t r=dns_gethostbyname_addrtype(endpoint,&a,done,nullptr,LWIP_DNS_ADDRTYPE_IPV4);
  if(r!=ERR_INPROGRESS)done(nullptr,r==ERR_OK?&a:nullptr,nullptr);
}
static uint32_t resolve(){
  if(phase.load()!=1){phase.store(1);if(tcpip_try_callback(start,nullptr)!=ERR_OK){phase.store(0);return 0;}}
  uint32_t t=millis();while(phase.load()!=2 && millis()-t<4500 && !parkRadio.load())delay(10);
  if(phase.load()!=2)return 0;phase.store(0);return address;
}
}
struct Layer {
  mbedtls_ssl_context ssl;mbedtls_ssl_config cfg;
  mbedtls_x509_crt roots;
  bool initialized=false,checkedLeaf=false;
  // SDK does not enable HAVE_TIME_DATE. Independently reject every out-of-date
  // chain member without clearing any hostname, signature or trust failures.
  static int verify(void *ctx,mbedtls_x509_crt *c,int depth,uint32_t *flags){
    time_t now=time(nullptr);struct tm utc{};
    if(!gmtime_r(&now,&utc))return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
    auto stamp=[](int y,int m,int d,int h,int i,int s)->int64_t{
      return ((((int64_t(y)*100+m)*100+d)*100+h)*100+i)*100+s;
    };
    auto date=[stamp](const mbedtls_x509_time &v){return stamp(v.year,v.mon,v.day,v.hour,v.min,v.sec);};
    auto current=stamp(utc.tm_year+1900,utc.tm_mon+1,utc.tm_mday,utc.tm_hour,utc.tm_min,utc.tm_sec);
    if(current<date(c->valid_from))*flags|=MBEDTLS_X509_BADCERT_FUTURE;
    if(current>date(c->valid_to))*flags|=MBEDTLS_X509_BADCERT_EXPIRED;
    if(depth==0)((Layer*)ctx)->checkedLeaf=true;
    return 0;
  }
  void clear(){if(initialized){mbedtls_ssl_free(&ssl);mbedtls_ssl_config_free(&cfg);mbedtls_x509_crt_free(&roots);initialized=false;}}
  bool setup(const char *key,const char *id){
    mbedtls_ssl_init(&ssl);mbedtls_ssl_config_init(&cfg);initialized=true;checkedLeaf=false;mbedtls_x509_crt_init(&roots);
    if(mbedtls_ssl_config_defaults(&cfg,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT))return false;
    mbedtls_ssl_conf_min_tls_version(&cfg,MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&cfg,MBEDTLS_SSL_VERSION_TLS1_2);
    if(key){
      if(strlen(key)!=64 || strspn(key,"0123456789abcdefABCDEF")!=64)return false;
      static const int ciphers[]={0x00a8,0x00a9,0};mbedtls_ssl_conf_ciphersuites(&cfg,ciphers);
      uint8_t bytes[32];for(unsigned i=0;i<32;++i){char h[3]={key[2*i],key[2*i+1],0};bytes[i]=strtoul(h,nullptr,16);}
      int rc=mbedtls_ssl_conf_psk(&cfg,bytes,32,(const uint8_t*)id,strlen(id));
      mbedtls_platform_zeroize(bytes,sizeof(bytes));if(rc)return false;
    }else{
      mbedtls_ssl_conf_authmode(&cfg,MBEDTLS_SSL_VERIFY_REQUIRED);
      if(mbedtls_x509_crt_parse(&roots,(const unsigned char*)rootsPEM,sizeof(rootsPEM))!=0)return false;
      mbedtls_ssl_conf_ca_chain(&cfg,&roots,nullptr);
      mbedtls_ssl_conf_verify(&cfg,verify,this);
    }
    if(mbedtls_ssl_setup(&ssl,&cfg))return false;
    return key || !mbedtls_ssl_set_hostname(&ssl,endpoint);
  }
};
class CharmSocket:public Stream {
  NetworkClientSecure direct;
  NetworkClient tcp;
  Layer outer,inner;
  BinaryWS<CharmSocket> ws;
  const char *key=nullptr,*id=nullptr;
  uint32_t deadline=0;
  bool remote=false,live=false;
  uint8_t buf[1024];int pos=0,count=0;
  static bool validClock(){time_t now=time(nullptr);return now>=1796083200LL && now<4102444800LL;}
  bool within(){return !parkRadio.load() && WiFi.isConnected() && int32_t(deadline-millis())>0;}
  static bool waitTLS(int n){return n==MBEDTLS_ERR_SSL_WANT_READ || n==MBEDTLS_ERR_SSL_WANT_WRITE;}
  static int netSend(void *ctx,const unsigned char *b,size_t n){
    auto &s=*(CharmSocket*)ctx;int r=::send(s.tcp.fd(),b,n,MSG_DONTWAIT);
    if(r<0 && (errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return MBEDTLS_ERR_SSL_WANT_WRITE;
    return r>0?r:MBEDTLS_ERR_SSL_INTERNAL_ERROR;
  }
  static int netRead(void *ctx,unsigned char *b,size_t n){
    auto &s=*(CharmSocket*)ctx;int r=::recv(s.tcp.fd(),b,n,MSG_DONTWAIT);
    if(r<0 && (errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return MBEDTLS_ERR_SSL_WANT_READ;
    return r>=0?r:MBEDTLS_ERR_SSL_INTERNAL_ERROR;
  }
  static int wsSend(void *ctx,const unsigned char *b,size_t n){
    auto &s=*(CharmSocket*)ctx;size_t chunk=n>32768?32768:n;
    return s.ws.send(2,b,chunk)?(int)chunk:MBEDTLS_ERR_SSL_INTERNAL_ERROR;
  }
  static int wsRead(void *ctx,unsigned char *b,size_t n){
    int r=((CharmSocket*)ctx)->ws.read(b,n);
    return r>0?r:r==0?MBEDTLS_ERR_SSL_WANT_READ:MBEDTLS_ERR_SSL_INTERNAL_ERROR;
  }
  bool negotiate(Layer &l,bool nested){
    mbedtls_ssl_set_bio(&l.ssl,this,nested?wsSend:netSend,nested?wsRead:netRead,nullptr);
    deadline=millis()+7000;
    while(within()){
      int n=mbedtls_ssl_handshake(&l.ssl);if(!n)return true;
      if(!waitTLS(n))return false;delay(2);
    }return false;
  }
  bool writeAll(Layer &l,const uint8_t *p,size_t n){
    while(n && within()){
      int r=mbedtls_ssl_write(&l.ssl,p,n>2048?2048:n);
      if(waitTLS(r)){delay(2);continue;}
      if(r<=0)return false;p+=r;n-=r;
    }return !n;
  }
  bool upgrade(const char *token){
    unsigned char nonce[16],challenge[64]={},expected[32]={},digest[20];size_t out;
    random(nonce,16);
    if(mbedtls_base64_encode(challenge,sizeof(challenge),&out,nonce,16)||out!=24)return false;
    memcpy(challenge+24,"258EAFA5-E914-47DA-95CA-C5AB0DC85B11",36);
    if(psa_hash_compute(PSA_ALG_SHA_1,challenge,60,digest,sizeof(digest),&out)!=PSA_SUCCESS || out!=20)return false;
    if(mbedtls_base64_encode(expected,sizeof(expected),&out,digest,20)||out!=28)return false;
    challenge[24]=0;char request[400];
    int n=snprintf(request,sizeof(request),"GET /v1/charm HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: %s\r\nAuthorization: Bearer %s\r\n\r\n",endpoint,challenge,token);
    deadline=millis()+5000;
    bool sent=n>0 && n<(int)sizeof(request) && push((uint8_t*)request,n);
    mbedtls_platform_zeroize(request,sizeof(request));
    return sent && ws.response((char*)expected);
  }
public:
  CharmSocket():ws(*this){}
  void random(uint8_t *p,size_t n){esp_fill_random(p,n);}
  bool push(const uint8_t *p,size_t n){return writeAll(outer,p,n);}
  int pull(uint8_t *p,size_t n){int r=mbedtls_ssl_read(&outer.ssl,p,n);return waitTLS(r)?0:r>0?r:-1;}
  bool next(uint8_t *p){while(within()){int n=pull(p,1);if(n)return n==1;delay(2);}return false;}
  void setPreSharedKey(const char *name,const char *k){id=name;key=k;direct.setPreSharedKey(name,k);}
  void setCiphers(const int *c){direct.setCiphers(c);}
  void setHandshakeTimeout(int s){direct.setHandshakeTimeout(s);}
  bool connect(IPAddress ip,int port,int ms){remote=false;return direct.connect(ip,port,ms);}
  bool connectAway(const char *token){
    remote=true;live=false;ws.reset();pos=count=0;
    if(!key || !id || strlen(token)!=64 || strspn(token,"0123456789abcdef")!=64 || !strcasecmp(token,key))return false;
    if(!validClock()){
      configTime(0,0,"time.cloudflare.com","pool.ntp.org");
      uint32_t t=millis();while(!validClock() && millis()-t<8000 && !parkRadio.load())delay(50);
    }
    if(!validClock() || parkRadio.load() || psa_crypto_init()!=PSA_SUCCESS)return false;
    uint32_t ip=CharmDNS::resolve();if(!ip || parkRadio.load() || !tcp.connect(IPAddress(ip),443,3000))return false;
    tcp.setNoDelay(true);
    if(!outer.setup(nullptr,nullptr) || !negotiate(outer,false) || !outer.checkedLeaf || mbedtls_ssl_get_verify_result(&outer.ssl)!=0 || !validClock())return false;
    if(!upgrade(token) || !inner.setup(key,id) || !negotiate(inner,true))return false;
    return live=true;
  }
  void stop(){
    if(!remote){direct.stop();return;}
    if(live && !parkRadio.load()){deadline=millis()+150;ws.send(8,nullptr,0);}
    live=false;tcp.stop();inner.clear();outer.clear();pos=count=0;
  }
  bool connected(){return remote?live:direct.connected();}
  int available() override {
    if(!remote)return direct.available();if(!live)return 0;
    if(pos<count)return count-pos;
    deadline=millis()+800;
    int r=mbedtls_ssl_read(&inner.ssl,buf,sizeof(buf));
    if(waitTLS(r))return 0;if(r<=0){live=false;return 0;}
    pos=0;count=r;return count;
  }
  int peek() override {if(!remote)return direct.peek();return available()?buf[pos]:-1;}
  int read() override {if(!remote)return direct.read();return available()?buf[pos++]:-1;}
  int read(uint8_t *p,size_t n){if(!remote)return direct.read(p,n);size_t take=available();if(take>n)take=n;memcpy(p,buf+pos,take);pos+=take;return take;}
  using Print::write;
  size_t write(uint8_t b) override{return write(&b,1);}
  size_t write(const uint8_t *p,size_t n) override {
    if(!remote)return direct.write(p,n);if(!live)return 0;deadline=millis()+1800;
    if(!writeAll(inner,p,n)){live=false;return 0;}return n;
  }
  void flush() override {if(!remote)direct.flush();}
};
