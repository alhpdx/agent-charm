#pragma once
// Client WebSocket codec. IO::pull is nonblocking (0 = no data, -1 = fatal).
// No whole frames buffered; control payloads are the only exception.
template<class IO> class BinaryWS {
  IO &io;
  uint8_t hdr[4],ctrl[125],op=0;
  size_t got=0,left=0,used=0;
  bool fragment=false,failed=false;
  int fail(){failed=true;return -1;}
  static bool hasUpgrade(char *s){
    char *p=nullptr;
    for(char *v=strtok_r(s,", \t",&p);v;v=strtok_r(nullptr,", \t",&p))if(!strcasecmp(v,"upgrade"))return true;
    return false;
  }
public:
  BinaryWS(IO &io):io(io){}
  void reset(){got=left=used=0;fragment=failed=false;}
  bool response(const char *accept){
    char line[768];size_t pos=0;bool first=true,up=false,con=false,ok=false;
    for(int i=0;i<8192;++i){
      uint8_t c;if(!io.next(&c) || !c || pos>=sizeof(line)-1)return false;
      if(c!='\n'){line[pos++]=c;continue;}
      if(!pos || line[pos-1]!='\r')return false;
      line[--pos]=0;if(strchr(line,'\r'))return false;
      if(first){if(strncmp(line,"HTTP/1.1 101 ",13))return false;first=false;}
      else if(!pos)return up && con && ok;
      else {
        char *v=strchr(line,':');if(!v || v==line)return false;
        *v++=0;if(strpbrk(line," \t"))return false;
        while(*v==' '||*v=='\t')++v;
        char *e=v+strlen(v);while(e>v && (e[-1]==' '||e[-1]=='\t'))*--e=0;
        if(!strcasecmp(line,"Upgrade")){if(up || strcasecmp(v,"websocket"))return false;up=true;}
        if(!strcasecmp(line,"Connection"))con=con||hasUpgrade(v);
        if(!strcasecmp(line,"Sec-WebSocket-Accept")){if(ok || strcmp(v,accept))return false;ok=true;}
        if(!strcasecmp(line,"Sec-WebSocket-Protocol") || !strcasecmp(line,"Sec-WebSocket-Extensions") || !strcasecmp(line,"Transfer-Encoding"))return false;
      }
      pos=0;
    }
    return false;
  }
  bool send(uint8_t code,const uint8_t *p,size_t n){
    if(failed || n>32768 || (code>=8 && n>125))return false;
    uint8_t packet[1032];size_t k=0;
    packet[k++]=0x80|code;
    if(n<126)packet[k++]=0x80|n;
    else {packet[k++]=254;packet[k++]=n>>8;packet[k++]=n;}
    uint8_t mask[4];io.random(mask,4);memcpy(packet+k,mask,4);k+=4;
    size_t off=0;
    do {
      size_t chunk=n-off>1024?1024:n-off;
      for(size_t i=0;i<chunk;++i)packet[k+i]=p[off+i]^mask[(off+i)&3];
      if(!io.push(packet,k+chunk)){failed=true;return false;}
      k=0;off+=chunk;
    }while(off<n);
    return true;
  }
  int read(uint8_t *p,size_t size){
    if(failed)return -1;
    if(!size)return 0;
    for(int budget=0;budget<16;++budget){
      if(!left){
        while(got<2 || (hdr[1]==126 && got<4)){
          int r=io.pull(hdr+got,1);if(r<=0)return r<0?fail():0;++got;
        }
        if((hdr[0]&0x70)||hdr[1]>126)return fail();
        bool fin=hdr[0]&128;op=hdr[0]&15;
        left=hdr[1]==126?size_t(hdr[2])*256+hdr[3]:hdr[1];
        if(left>32768 || (hdr[1]==126 && left<126))return fail();
        got=used=0;
        if(op>=8){if(!fin || op>10 || left>125 || (op==8 && left==1))return fail();}
        else {if(op!=(fragment?0:2))return fail();fragment=!fin;if(!left)continue;}
      }
      if(op<8){
        int r=io.pull(p,left<size?left:size);if(r<0)return fail();left-=r;return r;
      }
      if(left){int r=io.pull(ctrl+used,left);if(r<=0)return r<0?fail():0;used+=r;left-=r;if(left)continue;}
      if(op==8){send(8,nullptr,0);return fail();}
      if(op==9 && !send(10,ctrl,used))return fail();
    }
    return 0;
  }
};
