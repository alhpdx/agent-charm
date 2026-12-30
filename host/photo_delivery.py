"""Deliver one staged photo inside an existing authenticated Wireless session."""
from pathlib import Path as P
import hashlib,json,time,zlib
BASE=P(__file__).resolve().parent
QUEUE=BASE/'photo-queue'
class PhotoRetry(RuntimeError):
    def __init__(self,reason,disconnect=False):super().__init__(reason);self.disconnect=disconnect

def sha(data):return hashlib.sha256(data).hexdigest()
def history(queue,record):
    record=dict(record);record['unix']=time.time()
    with (queue/'delivery-history.jsonl').open('a') as stream:stream.write(json.dumps(record,sort_keys=True)+'\n')

def push_back(sock,line):
    data=line+b'\n'
    if hasattr(sock,'buf'):sock.buf[:0]=data

def wait_line(sock,timeout):
    end=time.monotonic()+timeout
    while time.monotonic()<end:
        try:line=sock.read_until(b'\n',512).strip()
        except (ConnectionError,OSError) as ex:raise PhotoRetry('disconnect: '+str(ex),True)
        if not line:continue
        if line.startswith((b'READY C152 ',b'FACE ',b'CHARM ')):continue  # harmless late HELLO reply
        if line.startswith((b'PTT',b'HEAR ',b'WAKE ',b'DISMISS ')):
            push_back(sock,line)
            raise PhotoRetry('deferred for voice/dismiss input: '+line[:40].decode('ascii','replace'))
        if line.startswith((b'PIC VOICE',b'PIC BUSY')):raise PhotoRetry(line.decode('ascii','replace'))
        if line.startswith(b'PIC REJECT') or line.startswith(b'PIC MEMORY'):raise PhotoRetry(line.decode('ascii','replace'))
        if line.startswith((b'PIC MORE ',b'PIC DRAWN ')):return line
        push_back(sock,line)
        raise PhotoRetry('deferred unexpected session line: '+line[:60].decode('ascii','replace'))
    raise PhotoRetry('receiver response timeout',True)

def send(sock,data):
    try:n=sock.write(data)
    except (ConnectionError,OSError) as ex:raise PhotoRetry('disconnect during write: '+str(ex),True)
    if n!=len(data):raise PhotoRetry('disconnect during write',True)

def deliver_queued(sock,queue=QUEUE):
    queue=P(queue);path=queue/'queue.json'
    if not path.exists():return None
    manifest=json.loads(path.read_text())
    if manifest.get('status')=='delivered':return manifest.get('watch_ack')
    frame=(queue/'frame.rgb565').read_bytes();backup=(queue/'frame.backup.rgb565').read_bytes()
    if len(frame)!=185856 or frame!=backup or sha(frame)!=manifest['rgb565_sha256']:raise RuntimeError('staged frame integrity')
    crc=f'{zlib.crc32(frame):08x}'
    if crc!=manifest['rgb565_crc32']:raise RuntimeError('staged frame CRC')
    try:
        send(sock,f'PICW {crc}\n'.encode('ascii'))
        for offset in range(0,len(frame),2048):
            expected=f'PIC MORE {offset}'.encode()
            if wait_line(sock,5)!=expected:raise PhotoRetry('PIC MORE mismatch')
            chunk=frame[offset:offset+2048]
            send(sock,chunk)
        ack=wait_line(sock,12)
        expected=f'PIC DRAWN {len(frame)} {crc} 352x264'.encode()
        if ack!=expected:raise PhotoRetry('draw acknowledgment mismatch')
        manifest.update(status='delivered',watch_ack=ack.decode(),delivered_unix=time.time())
        path.write_text(json.dumps(manifest,indent=2)+'\n')
        history(queue,{'event':'delivered','ack':ack.decode(),'frame_sha256':manifest['rgb565_sha256']})
        return ack.decode()
    except PhotoRetry as ex:
        manifest['attempts']=int(manifest.get('attempts',0))+1
        manifest['status']='queued';manifest['last_error']=str(ex);manifest['last_attempt_unix']=time.time()
        path.write_text(json.dumps(manifest,indent=2)+'\n')
        history(queue,{'event':'retry_queued','reason':str(ex),'disconnect':ex.disconnect,'frame_sha256':manifest['rgb565_sha256']})
        raise

_next=0.
def deliver_when_idle(sock,queue=None):
    """Called from the voice loop. Never raises anything the voice service does not already handle."""
    global _next
    if time.monotonic()<_next:return None
    _next=time.monotonic()+1
    q=P(queue or QUEUE)
    try:
        if not (q/'queue.json').exists() or json.loads((q/'queue.json').read_text()).get('status')!='queued':return None
        ack=deliver_queued(sock,q)
        print('Photo delivered:',ack,flush=True)
        return ack
    except PhotoRetry as ex:
        _next=time.monotonic()+8
        print('Photo waiting:',str(ex)[:120],flush=True)
        if ex.disconnect:raise ConnectionError('photo link: '+str(ex)[:80])
        return None
    except Exception as ex:
        _next=time.monotonic()+30
        print('Photo error contained:',type(ex).__name__,str(ex)[:120],flush=True)
        return None
