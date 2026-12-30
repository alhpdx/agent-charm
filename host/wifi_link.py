"""Talk to the charm over paired Wi-Fi, falling back to USB."""
from pathlib import Path
import select,shutil,socket,ssl,subprocess,sys,time
from contextlib import contextmanager
from link import connect,serial

def tls_python():
    """TLS PSK needs Python 3.13+. The speech libraries may want an older one, so the two can differ."""
    if getattr(ssl,'HAS_PSK',False) and sys.version_info>=(3,13):return sys.executable
    found=shutil.which('python3.14') or shutil.which('python3.13')
    if not found:raise RuntimeError('Install Python 3.13 or later for the Wi-Fi link')
    return found

class Wireless:
    audio_window=6
    def __init__(self,sock):
        self.sock=sock
        self.buf=bytearray()
        sock.settimeout(4)
    def write(self,data):
        self.sock.sendall(data)
        return len(data)
    def fill(self):
        if select.select([self.sock],[],[],.2)[0]:
            data=self.sock.recv(16384)
            if not data:raise ConnectionError('Disconnected')
            self.buf.extend(data)
    def take(self,n):
        data=bytes(self.buf[:n])
        del self.buf[:n]
        return data
    def read(self,n):
        if not self.buf:self.fill()
        return self.take(n)
    def read_until(self,sep,limit):
        if sep not in self.buf:self.fill()
        end=self.buf.find(sep)
        if end<0:
            if len(self.buf)>=limit:raise ValueError('Bad header')
            return b''
        if end>=limit:raise ValueError('Bad header')
        return self.take(end+len(sep))

@contextmanager
def listener():
    parent,child=socket.socketpair()
    with parent:
        with child:
            fd=child.fileno()
            proc=subprocess.Popen([tls_python(),'wifi_server.py',str(fd)],pass_fds=(fd,))
        try:
            yield parent
        finally:
            parent.close()
            try:proc.wait(timeout=1)
            except subprocess.TimeoutExpired:
                proc.terminate()
                proc.wait()

def serve(session):
    if not Path('.watch-pair.json').exists():
        with connect() as device:session(device)
        return
    with listener() as lan:
        def pending():
            return bool(select.select([lan],[],[],0)[0])
        while not pending():
            try:
                with connect() as device:session(device,pending)
            except (OSError,serial.SerialException,TimeoutError,ValueError):
                select.select([lan],[],[],1)
        if lan.recv(7,socket.MSG_WAITALL)!=b'PAIRED\n':
            # A missing LAN address must not prevent wired operation.
            deadline=time.monotonic()+30
            with connect() as device:session(device,lambda:time.monotonic()>deadline)
            return
        session(Wireless(lan))
