"""Owned Windows DoT and DoQ fixtures with a temporary trusted root; no public DNS."""
import http.server,asyncio,ctypes,hashlib,os,pathlib,shutil,socket,socketserver,ssl,struct,subprocess,sys,tempfile,threading,time
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
from secure_dns_fixture import DotServer, Handler, QuicFixture
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    path=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if path.is_file():openssl=str(path)
if not openssl:raise RuntimeError("OpenSSL fixture tool unavailable")
class Answers:
    def __init__(self):self.count=0;self.seen=[];self.requests=[];self.mode="answered";self.lock=threading.Lock()
    def reply(self,q):
        assert len(q)>=17
        qid,flags,qd,an,ns,ar=struct.unpack_from("!6H",q);assert qd==1 and an==0 and ns==0 and not flags&0x8000
        off=12;labels=[]
        while q[off]:
            length=q[off];assert length<=63;off+=1;labels.append(q[off:off+length]);off+=length
        off+=1;typ,cls=struct.unpack_from("!HH",q,off);end=off+4
        name=b".".join(labels).lower()
        with self.lock:self.requests.append((name,typ))
        assert name in (b"contour-owned-dns.test",b"contour-ci.example.com",b"child.contour-ci.example.com") and cls==1 and typ in (1,28)
        with self.lock:self.count+=1;self.seen.append(typ);mode=self.mode
        if name in (b"contour-ci.example.com",b"child.contour-ci.example.com"):
            assert mode in ("gateway","gateway6","gateway_reject"),(name,mode)
            if mode=="gateway_reject":return struct.pack("!6H",qid,0x8183,1,0,0,0)+q[12:end]
            if mode=="gateway6" and typ==1:return struct.pack("!6H",qid,0x8180,1,0,0,0)+q[12:end]
            payload=socket.inet_pton(socket.AF_INET if typ==1 else socket.AF_INET6,"127.0.0.1" if typ==1 else "::1")
            return struct.pack("!6H",qid,0x8180,1,1,0,0)+q[12:end]+b"\xc0\x0c"+struct.pack("!HHIH",typ,1,30,len(payload))+payload
        if mode=="dns_error":return struct.pack("!6H",qid,0x8183,1,0,0,0)+q[12:end]
        payload=socket.inet_pton(socket.AF_INET if typ==1 else socket.AF_INET6,"203.0.113.9" if typ==1 else "2001:db8::42")
        return struct.pack("!6H",qid,0x8180,1,1,0,0)+q[12:end]+b"\xc0\x0c"+struct.pack("!HHIH",typ,1,30,len(payload))+payload
class Target(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        assert self.path=="/owned" and self.headers["Host"]=="contour-ci.example.com"
        self.server.hits+=1;self.send_response(200);self.end_headers();self.wfile.write(b"owned-secure-dns")
class Target6(http.server.ThreadingHTTPServer):
    address_family=socket.AF_INET6
with tempfile.TemporaryDirectory(prefix="contour-secure-dns-") as tmp,DotServer(("127.0.0.1",0),Handler) as dot,http.server.ThreadingHTTPServer(("127.0.0.1",0),Target) as target,Target6(("::1",0),Target) as target6:
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI secure DNS fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest()
    dot.context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);dot.context.load_cert_chain(str(cert),str(key));dot.answers=Answers()
    target.hits=0;target_thread=threading.Thread(target=target.serve_forever);target_thread.start();target6.hits=0;target6_thread=threading.Thread(target=target6.serve_forever);target6_thread.start()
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
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","availability_reject","1"],check=True,timeout=65)
            assert answers.count==0,"Untrusted availability probe leaked DNS query"
            with answers.lock:answers.mode="answered"
        subprocess.run([str(test),"dot",f"127.0.0.1:{dot.server_address[1]}","custom-strict-reject"],check=True,timeout=50)
        assert dot.answers.count==0,"Untrusted custom DoT sent DNS"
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
            with answers.lock:answers.mode="gateway";offset=len(answers.requests)
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","scope","1"],check=True,timeout=45)
            with answers.lock:observed=answers.requests[offset:].copy()
            assert set(name for name,_ in observed)=={b"contour-ci.example.com",b"child.contour-ci.example.com"} and all(typ in (1,28) for _,typ in observed),("Unscoped bridge request leaked",kind,observed)
            assert all((name,1) in observed for name in (b"contour-ci.example.com",b"child.contour-ci.example.com")),("Expected exact/subdomain queries missing",kind,observed)
            with answers.lock:answers.mode="answered";offset=len(answers.requests)
            subprocess.run([str(test),kind,f"127.0.0.1:{p}","availability","1"],check=True,timeout=40)
            with answers.lock:observed=answers.requests[offset:].copy()
            assert observed and all(name==b"contour-owned-dns.test" for name,_ in observed),("Healthy availability repeated or queried a different name",kind,observed)
        with dot.answers.lock:dot.answers.mode="answered";offset=len(dot.answers.requests)
        subprocess.run([str(test),"dot",f"127.0.0.1:{dot.server_address[1]}","custom-strict"],check=True,timeout=50)
        with dot.answers.lock:
            observed=dot.answers.requests[offset:].copy()
            assert observed and all(name==b"contour-owned-dns.test" and typ in (1,28) for name,typ in observed) and (b"contour-owned-dns.test",1) in observed,"Strict custom DoT unexpected query"
            dot.answers.mode="gateway";offset=len(dot.answers.requests)
        hits=target.hits
        subprocess.run([str(test),"dot",f"127.0.0.1:{dot.server_address[1]}","custom-gateway",str(target.server_port)],check=True,timeout=70)
        with dot.answers.lock:
            observed=dot.answers.requests[offset:].copy()
            assert observed and all(name==b"contour-ci.example.com" and typ in (1,28) for name,typ in observed),"Strict custom DoT gateway unexpected query"
        assert target.hits==hits+1,"Strict custom DoT gateway did not reach owned target"
        print("PASS owned DoT/TLS and DoQ/QUIC A/AAAA, certificate rejection, NXDOMAIN, no fallback")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
        try:quic.stop()
        finally:dot.shutdown();listener.join();target.shutdown();target_thread.join();target6.shutdown();target6_thread.join()
