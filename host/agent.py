"""Connect the charm to your agent. This example speaks the OpenAI-compatible chat API.

Replace ask() to use anything else. It receives alternating user and assistant text, ending with the
user's new message, and returns {'reply': str, 'mood': 'calm' | 'joy' | 'care' | 'wonder', 'model': str}.
"""
import json,os,re,urllib.request
from pathlib import Path

CONFIG=Path(__file__).resolve().parent/'config.json'
SYSTEM=('You are {name}, a voice assistant speaking through a small round pocket charm. Answer in one to three short '
        'spoken sentences with no markdown. Begin with exactly one cue: [calm], [joy], [care] or [wonder].')

def ask(turns,session_id=None,config=None):
    c=config or json.loads(CONFIG.read_text())
    messages=[{'role':'system','content':SYSTEM.format(name=c.get('name','Agent'))}]
    messages+=[{'role':'assistant' if i%2 else 'user','content':t} for i,t in enumerate(turns)]
    headers={'Content-Type':'application/json'}
    # The key is read from the environment so it never has to be written into this folder.
    key=os.environ.get(c.get('key_env','AGENT_API_KEY'))
    if key:headers['Authorization']='Bearer '+key
    body=json.dumps({'model':c['model'],'messages':messages,'max_tokens':220}).encode()
    with urllib.request.urlopen(urllib.request.Request(c['url'],body,headers),timeout=28) as r:
        text=json.loads(r.read(200000))['choices'][0]['message']['content'].strip()
    cue=re.match(r'\[(calm|joy|care|wonder)\]\s*',text,re.I)
    reply=(text[cue.end():] if cue else text).strip()[:800]
    if not reply:raise ValueError('Empty reply')
    return {'reply':reply,'mood':cue[1].lower() if cue else 'calm','model':c['model']}
