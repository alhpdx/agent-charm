"""Decide whether the user is asking about their last photo and, if so, get the answer. Never raises into the voice service."""
import json,re,socket,time,urllib.parse,urllib.request
from pathlib import Path as P
H=P(__file__).resolve().parent;QUEUE=H/'photo-queue';CONF=H/'photo-vision.json'
RECENT=600;KEEP=86400;FRESH=120
OTHER=re.compile(r"\b(who am i\b(?! supposed)|my name|your name|who are you|remind|timer|alarm|weather|what time is it|what day is it|quiet mode|remember|calendar|schedule)\b",re.I)
NAMED=re.compile(r"\b(photo|picture|pic|image|screenshot|snapshot)s?\b",re.I)
TAKE=re.compile(r"\b(take|snap|capture|delete|send|draw|make|create|generate)\b.{0,20}\b(photo|picture|pic|image)",re.I)
POINT=re.compile(r"\b(this|that|these|those|it|its|it's|they|them|he|she|here|there|label|sign|receipt|say|says|read|see|look|looking|color|colour|how many|expire|expires|written|total|translate|describe|identify)\b",re.I)
# The photo model saying the answer is not there. For unsure questions that means: let the agent answer normally.
ABSENT=re.compile(r"\b(?:do not|don't|does not|doesn't|can not|cannot|can't|isn't|is not|not)\b.{0,25}\b(?:see|show|shown|know|tell|say|visible|mention|find|sure)\b|\bthere(?:'s| is| are)? (?:no|not|isn't|aren't)\b",re.I)
SORRY="I can't look at your photo right now."
_past=[];_id=None;_last=0.
def photo(q):
    try:
        m=json.loads((q/'queue.json').read_text());f=q/'current.jpg';age=time.time()-float(m['delivered_unix'])
        if m.get('status')=='delivered' and m.get('photo') and 0<=age<KEEP:return m['photo'],age,f.read_bytes()
    except (OSError,ValueError,KeyError,TypeError):pass
    return None
def pick(conf):
    """First address that accepts a connection, so one slow or missing route cannot use up the wait."""
    why=[]
    for u in conf.get('urls') or [conf['url']]:
        p=urllib.parse.urlsplit(u)
        try:
            socket.create_connection((p.hostname,p.port),timeout=1.5).close();return u
        except OSError as e:why.append(f'{p.hostname}: {type(e).__name__} {e}'[:90])
    raise ConnectionError('; '.join(why))
def call(jpeg,ask,conf):
    # Short limit for unsure questions, so a normal answer still fits inside the charm's 45 second wait.
    r=urllib.request.Request(pick(conf),jpeg,{'X-Charm-Key':conf['key'],'X-Ask':urllib.parse.quote(json.dumps(ask)),'Content-Type':'image/jpeg'})
    with urllib.request.urlopen(r,timeout=10 if ask['maybe'] else 18) as x:return json.loads(x.read(20000))
def answer(text,queue=None,conf=None,call=call):
    """A response dict for a photo question, or None to let the agent answer normally."""
    global _past,_id,_last
    named=bool(NAMED.search(text)) and not TAKE.search(text)
    if not named and (TAKE.search(text) or OTHER.search(text)):return None
    p=photo(P(queue or QUEUE))
    if not p:return dict(reply="I don't have a photo from you right now.",mood='calm',model='photo') if named and re.search(r"\b(my|the|this|that)\s+(last\s+)?(photo|picture|pic|image)",text,re.I) else None
    pid,age,jpeg=p
    # Just after a photo arrives or is discussed, let the photo model decide; later, need a pointing word.
    fresh=age<FRESH or (pid==_id and time.time()-_last<FRESH)
    if not named and not fresh and (age>RECENT or not POINT.search(text)):return None
    if pid!=_id:_id,_past=pid,[]
    try:
        c=conf or json.loads(CONF.read_text());r=call(jpeg,dict(q=text,maybe=not named,past=_past[-3:]),c)
        if not r.get('about'):return None
        reply=str(r['reply']).strip();assert reply
        if not named and ABSENT.search(reply.replace('\u2019',"'")):return None
    except Exception as e:
        print('Photo question failed:',type(e).__name__,str(e)[:400],flush=True)
        return dict(reply=SORRY,mood='calm',model='photo') if named else None
    _past=(_past+[[text,reply]])[-3:];_last=time.time();return dict(reply=reply,mood='calm',model='photo')
