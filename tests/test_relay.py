"""Linux/macOS loopback only. Python 3.13+ with PSK support; openssl 3 CLI."""
import asyncio as a
from pathlib import Path
import os,secrets,ssl,stat,subprocess as sp,sys,tempfile
from websockets.asyncio.client import connect
from websockets.exceptions import InvalidStatus,ConnectionClosed
ROOT=Path(__file__).resolve().parents[1]/'relay'
sys.path.insert(0,str(ROOT))
import bridge as b
assert __debug__ and ssl.HAS_PSK
LO='127.0.0.1'
PSK=secrets.token_bytes(32)
DATA=secrets.token_bytes(55121)
upstreams=0

def tls(ctx):
    ctx.minimum_version=ctx.maximum_version=ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers('PSK-AES128-GCM-SHA256')
    return ctx

async def mock(r,w):
    try:
        payload=await r.readexactly(len(DATA))
        for i in range(0,len(DATA),1703):
            w.write(payload[i:i+1703]); await w.drain(); await a.sleep(0)
        await r.read()
    except OSError: pass
    finally: w.close()

async def pipe(r,w):
    while data:=await r.read(641):
        w.write(data); await w.drain()

async def edge(r,w):
    rr,ww=await a.open_connection(LO,17852)
    tasks=[a.create_task(pipe(r,ww)),a.create_task(pipe(rr,w))]
    try: await a.wait(tasks,return_when=a.FIRST_COMPLETED)
    finally:
        for t in tasks: t.cancel()
        await a.gather(*tasks,return_exceptions=True)
        ww.close(); w.close()

async def exchange(ws,key):
    ctx=tls(ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT))
    ctx.check_hostname=False; ctx.verify_mode=ssl.CERT_NONE
    ctx.set_psk_client_callback(lambda hint:('test',key))
    inp,out=ssl.MemoryBIO(),ssl.MemoryBIO()
    inner=ctx.wrap_bio(inp,out,server_side=False)
    async def flush():
        while out.pending:
            buf=out.read(1081)
            if len(buf)>3: await ws.send([buf[:3],buf[3:]])
            else: await ws.send(buf)
    async def step(fn):
        while True:
            try: result=fn()
            except ssl.SSLWantReadError:
                await flush(); part=await ws.recv()
                assert isinstance(part,bytes) and 0<len(part)<=4096
                inp.write(part)
            else:
                await flush();return result
    await step(inner.do_handshake)
    assert inner.version()=='TLSv1.2'
    assert await step(lambda:inner.write(DATA))==len(DATA)
    reply=bytearray()
    while len(reply)<len(DATA): reply.extend(await step(lambda:inner.read(3000)))
    assert reply==DATA

async def exercise(tmp,token):
    global upstreams
    cert=tmp/'cert.pem';key=tmp/'key.pem'
    sp.run(['openssl','req','-x509','-nodes','-newkey','rsa:2048','-days','1','-subj','/CN='+b.HOST,'-addext','subjectAltName=DNS:'+b.HOST,'-keyout',key,'-out',cert],check=True,capture_output=True)
    server=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);server.load_cert_chain(cert,key)
    client=ssl.create_default_context(cafile=str(cert))
    voice=tls(ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER))
    voice.set_psk_server_callback(lambda ident: PSK if ident=='test' else b'')
    original=a.open_connection
    async def observe(host,port,*args,**kwargs):
        global upstreams
        assert host==LO and port in (47152,17852)
        if port==47152: upstreams+=1
        return await original(host,port,*args,**kwargs)
    a.open_connection=observe
    headers=[('Authorization','Bearer '+token.decode())]
    async with await a.start_server(mock,LO,47152,ssl=voice,ssl_handshake_timeout=4), await b.origin(LO,token) as origin, await a.start_server(edge,LO,0,ssl=server) as gateway:
        assert [s.getsockname() for s in origin.sockets]==[(LO,17852)]
        port=gateway.sockets[0].getsockname()[1]
        def dial(h=headers,path=b.PATH,host=b.HOST,**kw):
            return connect('wss://'+host+path,host=LO,port=port,proxy=None,ssl=client,server_hostname=b.HOST,compression=None,additional_headers=h,**kw)
        for ws,status in [(dial([]),401),(dial([('Authorization','Bearer '+'a'*64)]),401),(dial(headers*2),401),(dial(path=b.PATH+'?x'),404),(dial(host='wrong.invalid'),404),(dial(subprotocols=['x']),400),(dial(headers+[('Sec-WebSocket-Extensions','permessage-deflate')]),400)]:
            try: await ws
            except InvalidStatus as e: assert e.response.status_code==status
            else: raise AssertionError('unexpected authorization')
        assert upstreams==0
        print('PASS exact host/path, missing, incorrect and duplicate authorization, subprotocol and extension rejected before any upstream dial')
        for data,code in [('text',1003),(b'z'*32769,1009),(b'',1008)]:
            async with dial() as ws:
                await ws.send(data)
                try: await ws.recv()
                except ConnectionClosed as e: assert e.rcvd and e.rcvd.code==code,e
                else: raise AssertionError
        print('PASS text, oversized and empty messages rejected')
        async with dial() as ws:
            try: await exchange(ws,secrets.token_bytes(32))
            except (ssl.SSLError,ConnectionClosed): pass
            else: raise AssertionError('bad PSK')
        print('PASS inner endpoint rejected incorrect PSK')
        for _ in range(2):
            async with dial() as ws:
                assert ws.subprotocol is None and 'Sec-WebSocket-Extensions' not in ws.response.headers
                await exchange(ws,PSK)
        print('PASS two verified WSS sessions with inner TLS 1.2 PSK, fragmented binary streaming, 55121-byte exact echo per session and reconnect')
        async with dial(),dial(),dial():
            before=upstreams
            try: await dial()
            except InvalidStatus as e: assert e.response.status_code==503
            else: raise AssertionError
            assert before==upstreams
        print('PASS fourth concurrent session denied without upstream dial')
    await a.sleep(.1)

with tempfile.TemporaryDirectory(dir=Path(__file__).parent) as tmp:
    tmp=Path(tmp)
    def run(*args,ok=True):
        p=sp.run([sys.executable,'-I',ROOT/'bridge.py',*args],env=dict(os.environ,HOME=str(tmp)),capture_output=True)
        assert (p.returncode==0)==ok and not p.stdout
        return p.stderr
    for ip in ['127.0.0.1','192.0.2.2','10.0.0.2:9999','localhost','172.32.0.1','::1']: run('init',ip,'charm.example.com',ok=False)
    run('init','192.168.1.2','bad host',ok=False);run('init','192.168.1.2','charm.example.com');run('check')
    f=tmp/'.config/agent-charm/bridge.token';token=f.read_bytes()
    assert stat.S_IMODE(f.stat().st_mode)==0o600 and len(token)==64
    assert token not in run('init','192.168.1.3','charm.example.com',ok=False) and token==f.read_bytes()
    f.chmod(0o644);run('check',ok=False)
    print('PASS private destination validation, silent 0600 token creation, no overwrite and unsafe mode rejection')
    a.run(a.wait_for(exercise(tmp,token),25))
