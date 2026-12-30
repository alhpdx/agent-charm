"""Accept photos from an iPhone shortcut and feed the charm's photo queue in order. Key required; nothing else is served."""
import hashlib,hmac,io,json,os,sys,threading,time,zlib
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from pathlib import Path as P
from PIL import Image,ImageOps
os.umask(0o077);H=P(__file__).resolve().parent
KEY=(H/'phone.key').read_text().strip();Q=P(os.environ.get('QUEUE',H/'photo-queue'));IN=H/'inbox';IN.mkdir(exist_ok=True);Q.mkdir(exist_ok=True)
PORT=int(os.environ.get('PORT','47160'));MAX=25_000_000;KEEP=20
assert len(KEY)>=32
Image.MAX_IMAGE_PIXELS=80_000_000;lock=threading.Lock()
def frame(raw):
    im=ImageOps.exif_transpose(Image.open(io.BytesIO(raw))).convert('RGB')
    im=ImageOps.pad(im,(352,264),Image.LANCZOS,color=(0,0,0));p=im.tobytes();o=bytearray()
    for i in range(0,len(p),3):
        v=(p[i]>>3)<<11|(p[i+1]>>2)<<5|p[i+2]>>3;o+=v.to_bytes(2,'big')
    return bytes(o)
def sharp(raw):
    im=ImageOps.exif_transpose(Image.open(io.BytesIO(raw))).convert('RGB');im.thumbnail((1200,1200));o=io.BytesIO();im.save(o,'JPEG',quality=90);return o.getvalue()
def feed():
    """Move the oldest photo in only when the previous one is delivered, so a transfer is never overwritten."""
    with lock:
        w=sorted(IN.glob('*.rgb565'))
        if not w:return
        try:s=json.loads((Q/'queue.json').read_text()).get('status')
        except FileNotFoundError:s='delivered'
        except ValueError:return
        if s!='delivered':return
        b=w[0].read_bytes()
        for n in('frame.rgb565','frame.backup.rgb565'):(Q/n).write_bytes(b)
        j=w[0].with_suffix('.jpg');pid=w[0].stem
        if j.exists():(Q/'current.tmp').write_bytes(j.read_bytes());os.replace(Q/'current.tmp',Q/'current.jpg')
        else:pid=''
        (Q/'phone.tmp').write_text(json.dumps(dict(status='queued',photo=pid,source='iphone',rgb565_sha256=hashlib.sha256(b).hexdigest(),rgb565_crc32=f'{zlib.crc32(b):08x}')))
        os.replace(Q/'phone.tmp',Q/'queue.json');w[0].unlink();j.unlink(missing_ok=True)
class S(BaseHTTPRequestHandler):
    timeout=20
    def say(s,c,t):
        b=t.encode();s.send_response(c);s.send_header('Content-Type','text/plain; charset=utf-8');s.send_header('Content-Length',str(len(b)));s.send_header('Connection','close');s.end_headers();s.wfile.write(b);s.close_connection=True
    def do_POST(s):
        if s.path!='/photo' or not hmac.compare_digest(s.headers.get('X-Charm-Key','').encode(),KEY.encode()):return s.say(403,'Not allowed')
        try:n=int(s.headers.get('Content-Length',''))
        except ValueError:return s.say(411,'No photo received')
        if not 0<n<=MAX:return s.say(413,'That photo is too large')
        try:raw=s.rfile.read(n);b=frame(raw);j=sharp(raw)
        except Exception:return s.say(415,'The charm could not read that photo')
        with lock:
            if len(list(IN.glob('*.rgb565')))>=KEEP:return s.say(429,'The charm already has 20 photos waiting')
            t=IN/f'{time.time_ns()}.tmp';t.with_suffix('.jpg').write_bytes(j);t.write_bytes(b);t.rename(t.with_suffix('.rgb565'))
        feed();s.say(200,'Sent. The charm will show it when it is awake.')
    def log_message(s,*a):print(time.strftime('%H:%M:%S'),s.client_address[0],a[1] if len(a)>1 else '',flush=True)
def loop():
    while True:
        try:feed()
        except Exception as e:print('feed',type(e).__name__,flush=True)
        time.sleep(1)
if __name__=='__main__':
    threading.Thread(target=loop,daemon=True).start();ThreadingHTTPServer(('0.0.0.0',PORT),S).serve_forever()
