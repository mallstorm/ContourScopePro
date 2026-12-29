"""Owned Windows DoT and DoQ fixtures with a temporary trusted root; no public DNS."""
import http.server,asyncio,ctypes,hashlib,os,pathlib,shutil,socket,socketserver,ssl,struct,subprocess,sys,tempfile,threading,time
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
from aioquic.asyncio.server import QuicServer
from ctypes import wintypes
from aioquic.quic.configuration import QuicConfiguration
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    path=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if path.is_file():openssl=str(path)
if not openssl:raise RuntimeError("OpenSSL fixture tool unavailable")
def exact(sock,n):
    data=b""
    while len(data)<n:
        chunk=sock.recv(n-len(data))
        if not chunk:raise EOFError()
        data+=chunk
    return data
class Answers:
    def __init__(self):self.count=0;self.seen=[];self.mode="answered";self.lock=threading.Lock()
    def reply(self,q):
        assert len(q)>=17
        qid,flags,qd,an,ns,ar=struct.unpack_from("!6H",q);assert qd==1 and an==0 and ns==0 and not flags&0x8000
        off=12;labels=[]
        while q[off]:
            length=q[off];assert length<=63;off+=1;labels.append(q[off:off+length]);off+=length
        off+=1;typ,cls=struct.unpack_from("!HH",q,off);end=off+4
        name=b".".join(labels).lower();assert name in (b"contour-owned-dns.test",b"contour-ci.example.com") and cls==1 and typ in (1,28)
        with self.lock:self.count+=1;self.seen.append(typ);mode=self.mode
        if name==b"contour-ci.example.com":
            assert mode in ("gateway","gateway6","gateway_reject"),(name,mode)
            if mode=="gateway_reject":return struct.pack("!6H",qid,0x8183,1,0,0,0)+q[12:end]
            if mode=="gateway6" and typ==1:return struct.pack("!6H",qid,0x8180,1,0,0,0)+q[12:end]
            payload=socket.inet_pton(socket.AF_INET if typ==1 else socket.AF_INET6,"127.0.0.1" if typ==1 else "::1")
            return struct.pack("!6H",qid,0x8180,1,1,0,0)+q[12:end]+b"\xc0\x0c"+struct.pack("!HHIH",typ,1,30,len(payload))+payload
        if mode=="dns_error":return struct.pack("!6H",qid,0x8183,1,0,0,0)+q[12:end]
        payload=socket.inet_pton(socket.AF_INET if typ==1 else socket.AF_INET6,"203.0.113.9" if typ==1 else "2001:db8::42")
        return struct.pack("!6H",qid,0x8180,1,1,0,0)+q[12:end]+b"\xc0\x0c"+struct.pack("!HHIH",typ,1,30,len(payload))+payload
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
class Target(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        assert self.path=="/owned" and self.headers["Host"]=="contour-ci.example.com"
        self.server.hits+=1;self.send_response(200);self.end_headers();self.wfile.write(b"owned-secure-dns")
class Target6(http.server.ThreadingHTTPServer):
    address_family=socket.AF_INET6
with tempfile.TemporaryDirectory(prefix="contour-secure-dns-") as tmp,DotServer(("127.0.0.1",0),Handler) as dot,http.server.ThreadingHTTPServer(("127.0.0.1",0),Target) as target,Target6(("::1",0),Target) as target6:
    target.hits=0;target_thread=threading.Thread(target=target.serve_forever);target_thread.start();target6.hits=0;target6_thread=threading.Thread(target=target6.serve_forever);target6_thread.start()
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI secure DNS fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest()
    dot.context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);dot.context.load_cert_chain(str(cert),str(key));dot.answers=Answers()
    listener=threading.Thread(target=dot.serve_forever,name="owned-dot");listener.start()
    quic=QuicFixture(cert,key,Answers())
    try:
        quic.start()
        endpoints=[("dot",dot.server_address[1],dot.answers),("doq",quic.port,quic.answers)]
        for kind,p,answers in endpoints:
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","reject"],check=True,timeout=65);assert answers.count==0,f"Untrusted certificate reached DNS query: {kind} {answers.seen}"
        for kind,p,answers in endpoints:
            with answers.lock:answers.mode="gateway"
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","gateway_reject",str(target.server_port)],check=True,timeout=70)
            assert answers.count==0 and target.hits==0,"Untrusted secure gateway leaked request"
            with answers.lock:answers.mode="answered"
        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
        def verify_queries(kind,answers,offset):
            # sing-box 1.14.11 TLS queryMultiplexer enables probeReuse. Each
            # fresh process may additionally issue A and AAAA for the SAME
            # question name to test connection reuse. See upstream
            # dns/transport/multiplexer.go executeReuseProbe, tls.go probeReuse.
            # The main A/AAAA results are checked byte-for-byte by the native
            # test; only these bounded additional same-name probes are allowed.
            time.sleep(.2)
            with answers.lock:seen=answers.seen[offset:].copy()
            maximum=3 if kind=="dot" else 1
            assert all(x in (1,28) for x in seen) and 1<=seen.count(1)<=maximum and 1<=seen.count(28)<=maximum,(kind,seen)
            print(f"Observed owned {kind} qtypes: {seen}",flush=True)
            return offset+len(seen)
        def exercise(kind,p,answers,mode,offset):
            try:
                subprocess.run([str(test),kind,f"127.0.0.1:{p}",mode],check=True,timeout=50)
            finally:
                with answers.lock:observed=answers.seen[offset:].copy()
                print(f"Observed owned {kind} {mode} before verification: {observed}",flush=True)
            return verify_queries(kind,answers,offset)
        for kind,p,answers in endpoints:
            offset=exercise(kind,p,answers,"answered",0)
            with answers.lock:answers.mode="dns_error"
            exercise(kind,p,answers,"dns_error",offset)
        for kind,p,answers in endpoints:
            with answers.lock:answers.mode="gateway";before=answers.count
            hits=target.hits
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","gateway",str(target.server_port)],check=True,timeout=70)
            assert target.hits==hits+1 and answers.count>before,"Actual selected secure gateway target not reached"
            with answers.lock:seen=answers.seen[before:].copy()
            assert 1<=seen.count(1)<=2 and seen.count(28)<=1 and all(x in (1,28) for x in seen),(kind,seen)
            with answers.lock:answers.mode="gateway6";before=answers.count
            hits6=target6.hits
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","gateway6",str(target6.server_port)],check=True,timeout=70)
            assert target6.hits==hits6+1 and target.hits==hits+1,"Actual AAAA-only IPv6 HTTP target not reached"
            verify_queries(kind,answers,before)
            with answers.lock:answers.mode="gateway_reject";before=answers.count
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","gateway_reject",str(target.server_port)],check=True,timeout=70)
            assert target.hits==hits+1 and target6.hits==hits6+1 and answers.count>before,"NXDOMAIN must not reach target"
            verify_queries(kind,answers,before)
        print("PASS owned DoT/TLS and DoQ/QUIC A/AAAA, certificate rejection, NXDOMAIN, no fallback")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
        try:quic.stop()
        finally:dot.shutdown();listener.join();target.shutdown();target_thread.join();target6.shutdown();target6_thread.join()
