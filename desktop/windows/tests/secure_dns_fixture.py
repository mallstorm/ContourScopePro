"""Shared owned TLS/TCP and QUIC DNS server fixtures; no outbound requests."""
import asyncio,ctypes,socket,socketserver,ssl,threading
from ctypes import wintypes
from aioquic.asyncio.server import QuicServer
from aioquic.quic.configuration import QuicConfiguration
def exact(sock,n):
    data=b""
    while len(data)<n:
        chunk=sock.recv(n-len(data))
        if not chunk:raise EOFError()
        data+=chunk
    return data
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(5)
        try:
            with self.server.context.wrap_socket(self.request,server_side=True) as tls:
                while True:
                    n=int.from_bytes(exact(tls,2),"big");assert n>=12
                    reply=self.server.answers.reply(exact(tls,n));tls.sendall(len(reply).to_bytes(2,"big")+reply)
        except (OSError,EOFError,ssl.SSLError):return
class DotServer(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True;block_on_close=True
def quiet_udp_resets(sock):
    # Each native query launches and terminates its own QUIC process. An old
    # retransmission to its now-closed UDP port can give the shared Windows
    # receive socket WSAECONNRESET (ICMP Port Unreachable). CPython proactor
    # datagram receive can lose its next read in this situation.
    # Only this owned fixture socket is adjusted; no system setting, TLS,
    # production resolver, or DNS assertion is changed.
    # Microsoft Winsock IOCTLs: SIO_UDP_CONNRESET, _WSAIOW(IOC_VENDOR, 12).
    # https://learn.microsoft.com/en-us/windows/win32/winsock/winsock-ioctls
    # https://github.com/python/cpython/issues/91227
    ws=ctypes.WinDLL("Ws2_32.dll")
    ioctl=ws.WSAIoctl
    ioctl.argtypes=[ctypes.c_size_t,wintypes.DWORD,ctypes.c_void_p,wintypes.DWORD,
                    ctypes.c_void_p,wintypes.DWORD,ctypes.POINTER(wintypes.DWORD),
                    ctypes.c_void_p,ctypes.c_void_p]
    ioctl.restype=ctypes.c_int
    flag=wintypes.BOOL(False);returned=wintypes.DWORD()
    if ioctl(sock.fileno(),0x9800000C,ctypes.byref(flag),ctypes.sizeof(flag),
             None,0,ctypes.byref(returned),None,None)!=0:
        raise OSError(ws.WSAGetLastError(),"SIO_UDP_CONNRESET fixture failed")
class ReportingQuicServer(QuicServer):
    def error_received(self,exc):
        print(f"Owned DoQ datagram socket error: {exc!r}",flush=True)
class QuicFixture:
    def __init__(self,cert,key,answers):
        self.cert,self.key,self.answers=cert,key,answers;self.ready=threading.Event();self.error=None
        self.port=0;self.errors=[]
    def start(self):
        async def run():
            self.loop=asyncio.get_running_loop();self.done=asyncio.Event();tasks=set()
            async def handle(reader,writer):
                try:
                    packet=await asyncio.wait_for(reader.readexactly(2),5);n=int.from_bytes(packet,"big");assert n>=12
                    q=await asyncio.wait_for(reader.readexactly(n),5);assert q[:2]==b"\0\0","DoQ query ID must be zero"
                    reply=self.answers.reply(q);writer.write(len(reply).to_bytes(2,"big")+reply);writer.write_eof()
                except (OSError,EOFError,asyncio.IncompleteReadError,asyncio.TimeoutError):pass
            def finished(task):
                tasks.discard(task)
                if not task.cancelled():
                    error=task.exception()
                    if error is not None:self.errors.append(error);print(f"Owned DoQ stream failure: {error!r}",flush=True)
            def incoming(reader,writer):
                task=asyncio.create_task(handle(reader,writer));tasks.add(task);task.add_done_callback(finished)
            config=QuicConfiguration(is_client=False,alpn_protocols=["doq"]);config.load_cert_chain(str(self.cert),str(self.key))
            udp=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
            try:
                udp.bind(("127.0.0.1",0));quiet_udp_resets(udp);self.port=udp.getsockname()[1]
                # Equivalent to aioquic 1.3.0 serve(), but transfer the already
                # owned/configured socket to asyncio without closing/rebinding.
                _,server=await self.loop.create_datagram_endpoint(lambda:ReportingQuicServer(configuration=config,stream_handler=incoming),sock=udp)
            except BaseException:udp.close();raise
            print(f"Owned DoQ fixture listening on {self.port}; UDP reset notifications suppressed on this socket only",flush=True)
            self.ready.set()
            try:await self.done.wait()
            finally:
                server.close()
                if tasks:await asyncio.gather(*list(tasks),return_exceptions=True)
        def thread():
            try:asyncio.run(run())
            except Exception as e:self.error=e;self.ready.set()
        self.thread=threading.Thread(target=thread,name="owned-doq");self.thread.start()
        if not self.ready.wait(10):raise RuntimeError("DoQ fixture did not start")
        if self.error:raise self.error
    def stop(self):
        if self.thread.is_alive():self.loop.call_soon_threadsafe(self.done.set)
        self.thread.join(timeout=15)
        if self.thread.is_alive():raise RuntimeError("DoQ fixture did not stop")
        if self.error:raise self.error
        if self.errors:raise RuntimeError(f"Owned DoQ stream errors: {self.errors!r}")
