"""Pair the charm or save a hotspot, over USB. usage: setup_charm.py pair | hotspot | clear-hotspot
Passwords are typed here, sent over the cable, and never printed or saved on this computer."""
import getpass,ipaddress,json,os,re,secrets,stat,struct,sys,time,warnings
from pathlib import Path
from link import connect,serial
HERE=Path(__file__).resolve().parent;PAIR=HERE/'.watch-pair.json';TOKEN=Path.home()/'.config/agent-charm/bridge.token'

def network(name,password):
    n,p=name.strip().encode(),password.encode()
    if not 1<=len(n)<=32:raise ValueError('The network name must be 1 to 32 bytes.')
    if not 8<=len(p)<=63:raise ValueError('The password must be 8 to 63 bytes.')
    if b'\0' in n+p:raise ValueError('That contains a character that cannot be used.')
    return n,p

def pairing(name,password,address,key):
    return struct.pack('33s65s16s65s',*network(name,password),str(ipaddress.IPv4Address(address)).encode(),key.encode()).hex()

def hotspot(name,password,token):
    # iPhones broadcast a curly apostrophe. A typed straight one would never match.
    return struct.pack('33s65s65s',*network(name.replace("'",'\u2019'),password),token.encode()).hex()

def secret(path,pattern):
    i=path.lstat()
    if not stat.S_ISREG(i.st_mode) or i.st_uid!=os.getuid() or stat.S_IMODE(i.st_mode)!=0o600:raise ValueError(f'{path} must be a private file (chmod 600)')
    t=path.read_text().strip()
    if not re.fullmatch(pattern,t):raise ValueError(f'{path} is not valid')
    return t

def write(d,line):
    b=b'\n'+line.encode()+b'\n'
    for i in range(0,len(b),64):d.write(b[i:i+64]);d.flush();time.sleep(.02)

def reply(d,prefixes,seconds):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        line=d.read_until(b'\n',512).strip()
        if line.startswith(prefixes):return line.decode('ascii','replace')

def ask():
    warnings.simplefilter('error',getpass.GetPassWarning)
    name=input('Wi-Fi name: ');p=getpass.getpass('Password (hidden): ')
    if p!=getpass.getpass('Same password again: '):raise ValueError('The passwords did not match.')
    return name,p

def main(mode):
    print('Stop voice.py first, plug the charm in with a data cable, and wake it with button A.')
    if mode=='pair':
        address=input('Fixed home IPv4 address of this computer: ').strip()
        if not ipaddress.IPv4Address(address).is_private:raise ValueError('Use the private address on your home network.')
        key=json.loads(PAIR.read_text())['key'] if PAIR.exists() else secrets.token_hex(32)
        value='PAIR '+pairing(*ask(),address,key);good='PAIRED'
        # Saved before sending, so a lost reply can never leave a key only the charm knows.
        fd=os.open(PAIR,os.O_WRONLY|os.O_CREAT|os.O_TRUNC,0o600)
        with os.fdopen(fd,'w') as f:json.dump({'address':address,'key':key},f)
    elif mode=='hotspot':value='AWY10 '+hotspot(*ask(),secret(TOKEN,'[0-9a-f]{64}'));good='AWY10 SAVED'
    elif mode=='clear-hotspot':value='AWY10 CLEAR';good='AWY10 SAVED'
    else:raise ValueError('usage: setup_charm.py pair | hotspot | clear-hotspot')
    with connect() as d:
        time.sleep(1);d.reset_input_buffer()
        if mode=='pair':write(d,'HELLO');ready=reply(d,(b'READY C152 v3 idle ',),6)
        else:write(d,'AWY10 CHECK');ready=reply(d,(b'AWY10 READY',),6)
        if not ready:raise ValueError('The charm is not awake and idle. For a hotspot, pair it with home Wi-Fi first.')
        write(d,value);answer=reply(d,(b'PAIR',) if mode=='pair' else (b'AWY10 SAVED',b'AWY10 FAILED',b'AWY10 BUSY'),8)
    if answer!=good:raise ValueError('Not saved: '+(answer or 'no answer'))
    print('Saved. The charm is restarting.')

if __name__=='__main__':
    try:main(sys.argv[1] if len(sys.argv)==2 else '')
    except (KeyboardInterrupt,EOFError):sys.exit('Cancelled')
    except (ValueError,OSError,serial.SerialException) as e:sys.exit(str(e))
