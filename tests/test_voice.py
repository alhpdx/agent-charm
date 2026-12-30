"""A pretend charm talks to the real voice loop over the real TLS PSK listener. Speech and agent models are stubbed."""
import http.server,json,os,re,secrets,socket,ssl,sys,threading,time,types,zlib
from pathlib import Path
H=Path(__file__).resolve().parents[1]/'host';sys.path.insert(0,str(H))
try:import serial
except ImportError:
    serial=types.ModuleType('serial');serial.SerialException=type('SE',(OSError,),{});t=types.ModuleType('serial.tools');p=types.ModuleType('serial.tools.list_ports');p.comports=lambda:[]
    sys.modules.update({'serial':serial,'serial.tools':t,'serial.tools.list_ports':p})
import agent,voice,wifi_server,setup_charm
from wifi_link import Wireless
n=0
def ok(m,v):
    global n;n+=1;print('PASS' if v else 'FAIL',m);assert v,m
seen=[]
class A(http.server.BaseHTTPRequestHandler):
    def do_POST(s):
        b=json.loads(s.rfile.read(int(s.headers['Content-Length'])));seen.append((b,s.headers.get('Authorization')))
        o=json.dumps({'choices':[{'message':{'content':'[joy] You said '+b['messages'][-1]['content']}}]}).encode()
        s.send_response(200);s.send_header('Content-Length',str(len(o)));s.end_headers();s.wfile.write(o)
    def log_message(s,*a):pass
web=http.server.HTTPServer(('127.0.0.1',0),A);threading.Thread(target=web.serve_forever,daemon=True).start()
os.environ['TEST_KEY']='example';C={'url':f'http://127.0.0.1:{web.server_port}/v1','model':'m','key_env':'TEST_KEY'}
real=agent.ask;agent.ask=lambda t,s=None:real(t,s,C)
heard=['hello there','what did I say','quiet mode on','','again please'];voice.transcribe=lambda b:heard.pop(0);AUDIO=secrets.token_bytes(20000);voice.speech.say=lambda t:(AUDIO,'stub')
voice.deliver_when_idle=lambda s:None
key=secrets.token_bytes(32);q=socket.socket();q.bind(('127.0.0.1',0));wifi_server.PORT=q.getsockname()[1];q.close()
local,child=socket.socketpair();threading.Thread(target=wifi_server.listen,args=(child,'127.0.0.1',key),daemon=True).start();time.sleep(.3)
def dial(k):
    c=ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT);c.check_hostname=False;c.verify_mode=ssl.CERT_NONE;c.minimum_version=c.maximum_version=ssl.TLSVersion.TLSv1_2
    c.set_ciphers('PSK-AES128-GCM-SHA256');c.set_psk_client_callback(lambda h:('C152',k));return c.wrap_socket(socket.create_connection(('127.0.0.1',wifi_server.PORT),5))
try:dial(secrets.token_bytes(32));bad=False
except OSError:bad=True
ok('wrong pairing key refused',bad)
w=dial(key);w.settimeout(8);f=w.makefile('rb');ok('paired charm accepted',local.recv(7)==b'PAIRED\n')
threading.Thread(target=lambda:voice.session(Wireless(local)),daemon=True).start()
def line():
    while True:
        l=f.readline().strip()
        if l==b'HELLO':w.sendall(b'READY C152 v3 idle v7 wifi 90\n')
        else:return l
greeted=f.readline().strip();w.sendall(b'READY C152 v3 idle v7 wifi 90\n');ok('greets the charm first',greeted==b'HELLO')
def talk(turn,mode=0):
    pcm=secrets.token_bytes(16000);w.sendall(f'PTT11 {turn} {len(pcm)} {zlib.crc32(pcm):08x} {mode}\n'.encode()+pcm);return line()
def audio(l):
    _,turn,size,crc,mood=l.split();size=int(size);got=b''
    while len(got)<size:
        if len(got)%8192==0:w.sendall(f'MORE {len(got)}\n'.encode())
        got+=f.read(min(8192,size-len(got)))
    w.sendall(b'FACE talking \n');return zlib.crc32(got)==int(crc,16) and got==AUDIO,int(mood)
ok('question answered with intact audio and mood',audio(talk(1))==(True,1));ok('key comes from the environment',seen[0][1]=='Bearer example')
ok('follow-up carries history',audio(talk(2))[0] and len(seen[1][0]['messages'])==4 and seen[1][0]['messages'][2]['content']=='You said hello there')
def page(l):
    m=re.match(rb'Q11 (\d+) (\d+) (\d+) (\d+) ?(.*)',l);w.sendall(b'ACK11 %s %s %s\n'%m.group(1,2,3));return m
m=page(talk(3));ok('quiet mode command',m[3]==b'0' and m[2]==b'1');m=page(line());total=int(m[3])
for _ in range(total-1):page(line())
ok('silence reported, not guessed',talk(4)==b'FAIL 4');m=page(talk(5,1));ok('quiet reply shown as text',b'You said again' in m[5])
r=bytes.fromhex(setup_charm.pairing('Home','password1','192.168.1.2','a'*64));ok('pairing record layout',len(r)==179 and r[98:109]==b'192.168.1.2')
r=bytes.fromhex(setup_charm.hotspot("Sam's phone",'password1','b'*64));ok('hotspot record layout',len(r)==163 and r[:33].rstrip(b'\0').decode()=='Sam\u2019s phone')
print('ALL',n,'PASS')
