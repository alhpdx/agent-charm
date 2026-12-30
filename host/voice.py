"""Push-to-talk voice for the charm: speech to text, your agent, text to speech. No audio is saved."""
import os,time,uuid,zlib
from pathlib import Path
os.chdir(Path(__file__).resolve().parent)
import numpy as np
import agent,photo_questions,speech
from link import wait,send,serial
from photo_delivery import deliver_when_idle
from quiet import command,pages,seconds,ON_TEXT,OFF_TEXT
from wifi_link import serve,Wireless

WHISPER=os.environ.get('WHISPER_MODEL','mlx-community/whisper-small-mlx')

def transcribe(pcm):
    import mlx_whisper
    x=np.frombuffer(pcm,dtype='<i2').astype('float32')/32768
    if not 6400<=len(x)<=192000:return ''
    # Ignore near-digital silence. Normalize quiet but intelligible speech.
    x=x-np.mean(x);peak=np.percentile(np.abs(x),99.8)
    if peak<0.002:return ''
    x=np.clip(x*min(25,.80/peak),-1,1).astype('float32')
    out=mlx_whisper.transcribe(x,path_or_hf_repo=WHISPER,language='en',temperature=0.,condition_on_previous_text=False,verbose=None)
    if not out['segments'] or all(s['no_speech_prob']>.72 for s in out['segments']):return ''
    text=out['text'].strip()
    return '' if len(text)>600 or len(text)>80+len(x)//400 else text

def receive(s,size):
    raw=bytearray();end=time.monotonic()+7
    while len(raw)<size and time.monotonic()<end:raw.extend(s.read(min(size-len(raw),8192)))
    if len(raw)!=size:raise TimeoutError('capture')
    return bytes(raw)

def show(s,turn,k,total,ms,body=''):
    s.write(f'Q11 {turn} {k} {total} {ms} {body}\n'.encode('ascii'))
    if wait(s,b'ACK11 ',4)!=f'ACK11 {turn} {k} {total}'.encode():raise ValueError('No charm confirmation')

def show_pages(s,turn,reply):
    group=pages(reply) or pages('No displayable text.')
    if len(group)>32:group=group[:31]+pages('Reply shortened. Ask for a shorter answer.')
    for k,page in enumerate(group):show(s,turn,k,len(group),int(seconds(page)*1000),page.split('^')[0].rstrip('|'))

def answer(s,turn,text,quiet,history,session_id):
    wanted=command(text)
    if wanted is not None:
        show(s,turn,int(wanted),0,0)
        if wanted:show_pages(s,turn,ON_TEXT)
        else:send(s,turn,speech.say(OFF_TEXT)[0],mood='calm')
        return history
    turns=history+[text]
    response=photo_questions.answer(text) or agent.ask(turns,session_id)
    if quiet:show_pages(s,turn,response['reply'])
    else:send(s,turn,speech.say(response['reply'])[0],mood=response.get('mood','calm'))
    return (turns+[response['reply']])[-16:]

def session(s,switch=None):
    s.write(b'HELLO\n');ready=wait(s,b'READY C152 v3 ',6)
    if isinstance(s,Wireless) and b' v7 wifi ' not in ready:raise ConnectionError('Wrong transport')
    print('Charm ready over','Wi-Fi' if isinstance(s,Wireless) else 'USB',flush=True)
    last=ping=time.monotonic();history=[];session_id=str(uuid.uuid4());alert=False
    while True:
        now=time.monotonic()
        if history and now-last>300:history=[];session_id=str(uuid.uuid4())
        if now-ping>2:s.write(b'HELLO\n');ping=now
        line=s.read_until(b'\n',256).strip()
        if line.startswith(b'READY '):alert=line.split()[3]==b'alert'
        if not line.startswith(b'PTT11 '):
            if switch and switch():return
            # Photos wait for a quiet moment: no alert and nothing half read.
            if isinstance(s,Wireless) and not alert and (not line or line.startswith(b'READY ')) and not s.buf:deliver_when_idle(s)
            continue
        _,turn,size,crc,mode=line.split();turn,size=int(turn),int(size)
        if not (0<turn<2**32 and 12800<=size<=384000 and size%2==0 and mode in (b'0',b'1')):raise ValueError('Bad header')
        start=time.monotonic();pcm=receive(s,size)
        try:
            if zlib.crc32(pcm)!=int(crc,16):raise ValueError('Bad CRC')
            text=transcribe(pcm)
            if not text:raise ValueError('Nothing heard')
            history=answer(s,turn,text,mode==b'1',history,session_id);last=time.monotonic()
            print(f'Answered turn {turn} in {last-start:.1f}s',flush=True)
        except Exception as e:
            print('Turn failed:',type(e).__name__,flush=True);s.write(f'FAIL {turn}\n'.encode())

if __name__=='__main__':
    speech.kokoro();print('Waiting for the charm',flush=True)
    while True:
        try:serve(session)
        except (ConnectionError,serial.SerialException,TimeoutError,ValueError,OSError) as e:
            if type(e)!=ConnectionError:print('Reconnecting:',type(e).__name__,flush=True)
            time.sleep(2)
