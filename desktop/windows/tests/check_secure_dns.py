"""Owned Windows DoT and DoQ fixtures with a temporary trusted root; no public DNS."""
import asyncio,ctypes,hashlib,os,pathlib,shutil,socket,socketserver,ssl,struct,subprocess,sys,tempfile,threading,time
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
from aioquic.asyncio import serve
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
        assert b".".join(labels).lower()==b"contour-owned-dns.test" and cls==1 and typ in (1,28)
        with self.lock:self.count+=1;self.seen.append(typ);mode=self.mode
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
class QuicFixture:
    def __init__(self,cert,key,answers):
        self.cert,self.key,self.answers=cert,key,answers;self.ready=threading.Event();self.error=None
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:s.bind(("127.0.0.1",0));self.port=s.getsockname()[1]
    def start(self):
        async def run():
            self.loop=asyncio.get_running_loop();self.done=asyncio.Event();tasks=set()
            async def handle(reader,writer):
                try:
                    packet=await asyncio.wait_for(reader.readexactly(2),5);n=int.from_bytes(packet,"big");assert n>=12
                    q=await asyncio.wait_for(reader.readexactly(n),5);assert q[:2]==b"\0\0","DoQ query ID must be zero"
                    reply=self.answers.reply(q);writer.write(len(reply).to_bytes(2,"big")+reply);writer.write_eof()
                except (OSError,EOFError,asyncio.IncompleteReadError,asyncio.TimeoutError):pass
            def incoming(reader,writer):
                task=asyncio.create_task(handle(reader,writer));tasks.add(task);task.add_done_callback(tasks.discard)
            config=QuicConfiguration(is_client=False,alpn_protocols=["doq"]);config.load_cert_chain(str(self.cert),str(self.key))
            server=await serve("127.0.0.1",self.port,configuration=config,stream_handler=incoming)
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
with tempfile.TemporaryDirectory(prefix="contour-secure-dns-") as tmp,DotServer(("127.0.0.1",0),Handler) as dot:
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
        for kind,p,answers in endpoints:
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","answered"],check=True,timeout=50)
            offset=verify_queries(kind,answers,0)
            with answers.lock:answers.mode="dns_error"
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","dns_error"],check=True,timeout=50)
            verify_queries(kind,answers,offset)
        print("PASS owned DoT/TLS and DoQ/QUIC A/AAAA, certificate rejection, NXDOMAIN, no fallback")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
        try:quic.stop()
        finally:dot.shutdown();listener.join()
