"""TLS endpoint for one paired watch. Requires Python 3.13 or later for TLS PSK."""
import json,select,socket,ssl,sys
from pathlib import Path

PORT=47152

def context(key):
    if len(key)!=32: raise ValueError('Invalid pairing key')
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version=ctx.maximum_version=ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers('PSK-AES128-GCM-SHA256:PSK-AES256-GCM-SHA384')
    ctx.set_psk_server_callback(lambda identity:key if identity=='C152' else b'')
    return ctx

def relay(local,remote):
    remote.settimeout(4)
    local.settimeout(4)
    local.sendall(b'PAIRED\n')
    while True:
        active=[remote] if remote.pending() else select.select([remote,local],[],[],55)[0]
        if not active:return
        for source in active:
            data=source.recv(16384)
            if not data:return
            (local if source is remote else remote).sendall(data)

def listen(local,address,key):
    ctx=context(key)
    with socket.create_server((address,PORT),backlog=2) as server:
        print('Waiting for paired watch on LAN',flush=True)
        while True:
            if local in select.select([server,local],[],[])[0]:return
            conn,_=server.accept()
            with conn:
                conn.settimeout(4)
                conn.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
                try:remote=ctx.wrap_socket(conn,server_side=True)
                except OSError:continue
                with remote:
                    try:relay(local,remote)
                    except OSError:pass
                    return

if __name__=='__main__':
    config=json.loads(Path('.watch-pair.json').read_text())
    with socket.socket(fileno=int(sys.argv[1])) as local:
        listen(local,config['address'],bytes.fromhex(config['key']))
