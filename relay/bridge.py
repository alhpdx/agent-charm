"""Fixed WebSocket origin for the charm. The inner TLS stream is opaque."""
import asyncio as a
import hmac
import ipaddress
import logging
import os
from pathlib import Path
import re
import secrets
import signal
import stat
import sys
from websockets.asyncio.server import ServerConnection, serve

HOST = 'charm.example.com'  # replaced by the saved relay.host
PATH = '/v1/charm'
CONFIG = Path.home() / '.config/agent-charm'
TOKEN = CONFIG / 'bridge.token'
LAN = CONFIG / 'voice.ip'
NAME = CONFIG / 'relay.host'
NETWORKS = tuple(map(ipaddress.ip_network, ('10.0.0.0/8','172.16.0.0/12','192.168.0.0/16')))
LOG = logging.getLogger('charm-silent')
LOG.disabled = True


def destination(value):
    addr = ipaddress.IPv4Address(value)
    if not any(addr in network for network in NETWORKS):
        raise ValueError
    return str(addr)


def check_dir():
    info = CONFIG.lstat()
    if not (stat.S_ISDIR(info.st_mode) and info.st_uid == os.getuid() and stat.S_IMODE(info.st_mode)==0o700):
        raise ValueError


def read_private(path):
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, 'rb') as f:
        info = os.fstat(fd)
        if not (stat.S_ISREG(info.st_mode) and info.st_uid==os.getuid() and info.st_nlink==1 and stat.S_IMODE(info.st_mode)==0o600):
            raise ValueError
        return f.read(128).removesuffix(b'\n')


def create(path, data):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600)
    with os.fdopen(fd, 'wb') as f:
        f.write(data)


def hostname(value):
    if len(value)>88 or not re.fullmatch(r'(?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)+[a-z]{2,}',value):
        raise ValueError
    return value


def initialize(ip, host):
    address, name = destination(ip), hostname(host)
    CONFIG.mkdir(mode=0o700, parents=True, exist_ok=True)
    check_dir()
    if any(map(os.path.lexists,(LAN,TOKEN,NAME))):
        raise ValueError
    create(TOKEN, secrets.token_hex(32).encode())
    create(LAN, address.encode()+b'\n')
    create(NAME, name.encode()+b'\n')


def settings():
    global HOST
    check_dir()
    token = read_private(TOKEN)
    if not re.fullmatch(b'[0-9a-f]{64}', token):
        raise ValueError
    HOST = hostname(read_private(NAME).decode('ascii'))
    return destination(read_private(LAN).decode('ascii')), token


class Limited(ServerConnection):
    count = 0
    def connection_made(self, transport):
        Limited.count += 1
        super().connection_made(transport)
        if Limited.count > 16:
            transport.abort()

    def connection_lost(self, exc):
        Limited.count -= 1
        super().connection_lost(exc)


async def to_voice(ws, writer):
    first = True
    while True:
        data = bytearray()
        async with a.timeout(6 if first else 90) as deadline:
            count = 0
            async for fragment in ws.recv_streaming():
                count += 1
                if count == 1:
                    deadline.reschedule(a.get_running_loop().time()+6)
                if not isinstance(fragment,bytes):
                    await ws.close(1003); return
                if count > 128 or len(data)+len(fragment)>32768:
                    await ws.close(1009); return
                data.extend(fragment)
        if not data:
            await ws.close(1008); return
        first = False
        writer.write(data)
        await a.wait_for(writer.drain(),5)


async def to_watch(ws, reader):
    first = True
    while True:
        data = await a.wait_for(reader.read(4096), 12 if first else 90)
        if not data: return
        first = False
        await a.wait_for(ws.send(data),5)


async def origin(ip, token):
    expected = b'Bearer '+token
    sessions = a.Semaphore(3)

    def authorize(ws, req):
        hdr = req.headers
        if req.path!=PATH or hdr.get_all('Host')!=[HOST]:
            return ws.respond(404,'Not found\n')
        auth = hdr.get_all('Authorization')
        if len(auth)!=1 or not hmac.compare_digest(auth[0].encode('utf8','replace'),expected):
            return ws.respond(401,'Unauthorized\n')
        if any(k in hdr for k in ('Sec-WebSocket-Extensions','Sec-WebSocket-Protocol','Origin')):
            return ws.respond(400,'Unsupported\n')
        if sessions.locked():
            return ws.respond(503,'Busy\n')

    async def handler(ws):
        if sessions.locked():
            await ws.close(1013); return
        async with sessions:
            writer = None
            tasks = []
            try:
                reader,writer = await a.wait_for(a.open_connection(ip,47152,limit=16384),3)
                tasks = [a.create_task(to_voice(ws,writer)),a.create_task(to_watch(ws,reader))]
                await a.wait(tasks,return_when=a.FIRST_COMPLETED)
            except OSError:
                await ws.close(1011)
            finally:
                for task in tasks: task.cancel()
                await a.gather(*tasks,return_exceptions=True)
                if writer:
                    writer.close()
                    try: await a.wait_for(writer.wait_closed(),1)
                    except OSError: writer.transport.abort()

    return await serve(handler,'127.0.0.1',17852,process_request=authorize,
        compression=None,subprotocols=None,server_header=None,logger=LOG,
        create_connection=Limited,backlog=16,open_timeout=4,close_timeout=2,
        ping_interval=25,ping_timeout=12,max_size=32768,max_queue=4,write_limit=16384)


async def main():
    stop = a.Event()
    loop = a.get_running_loop()
    for sig in (signal.SIGINT,signal.SIGTERM): loop.add_signal_handler(sig,stop.set)
    async with await origin(*settings()):
        await stop.wait()


if __name__=='__main__':
    os.umask(0o077)
    try:
        if len(sys.argv)==4 and sys.argv[1]=='init': initialize(*sys.argv[2:])
        elif sys.argv[1:]==['check']: settings()
        elif sys.argv[1:]==['run']: a.run(main())
        else: raise ValueError
    except (OSError,ValueError):
        sys.exit('Bridge unavailable: check arguments, existing files, modes, address and port.')
