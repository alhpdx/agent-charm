"""Watch protocol shared by the voice helper and bench checks."""
import os,time,zlib
import serial
from serial.tools.list_ports import comports

def connect():
    # Set CHARM_SERIAL when more than one ESP32-S3 is plugged in.
    want=os.environ.get('CHARM_SERIAL')
    matches=[p.device for p in comports() if (p.vid,p.pid)==(0x303a,0x1001) and want in (None,p.serial_number)]
    if len(matches)!=1: raise ConnectionError('Expected exactly one charm on USB, found %d'%len(matches))
    s=serial.Serial(port=None,baudrate=115200,timeout=.2,write_timeout=2,exclusive=True)
    s.port=matches[0]
    s.rts=False
    s.dtr=True
    s.open()
    return s

def wait(s,tag,seconds=4,trace=False):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        line=s.read_until(b'\n',256).strip()
        if trace and line.startswith((b'CHARM',b'FACE',b'DEMO',b'READY')):print(line.decode(errors='replace'),flush=True)
        if line.startswith(tag): return line
    raise TimeoutError(tag)

def send(s,turn,pcm,trace=False,*,mood='joy'):
    if not 0<len(pcm)<=960000 or len(pcm)%2: raise ValueError('Invalid audio length')
    tone={'calm':0,'joy':1,'care':2,'wonder':3}.get(mood,0)
    s.write(f'SAY {turn} {len(pcm)} {zlib.crc32(pcm):08x} {tone}\n'.encode())
    # TCP applies backpressure. Keep several blocks in flight while checking each receipt.
    window=getattr(s,'audio_window',1)
    sent=0
    for offset in range(0,len(pcm),8192):
        if wait(s,b'MORE ',trace=trace)!=f'MORE {offset}'.encode():raise ValueError('Bad acknowledgement')
        while sent<min(len(pcm),offset+8192*window):
            data=pcm[sent:sent+8192]
            if s.write(data)!=len(data):raise IOError('Voice write failed')
            sent+=len(data)
    wait(s,b'FACE talking',trace=trace)
