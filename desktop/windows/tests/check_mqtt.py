"""Owned independent MQTT 3.1.1 broker fixture: no external broker or account."""
import ctypes,hashlib,os,pathlib,shutil,socketserver,ssl,subprocess,sys,tempfile,threading,time
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if p.is_file():openssl=str(p)
if not openssl:raise RuntimeError("OpenSSL not available")
def field(s):return len(s).to_bytes(2,"big")+s
def read_exact(sock,n):
    result=b""
    while len(result)<n:
        block=sock.recv(n-len(result))
        if not block:raise EOFError("connection closed")
        result+=block
    return result
def packet(sock):
    h=read_exact(sock,1)[0];n=0
    for shift in range(0,28,7):
        b=read_exact(sock,1)[0];n|=(b&127)<<shift
        if b<128:break
    else:raise AssertionError("malformed remaining length")
    assert n<=256*1024
    return h,read_exact(sock,n)
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        sock=self.request;sock.settimeout(35)
        try:
            if self.server.secure:sock=self.server.tls.wrap_socket(sock,server_side=True)
            h,body=packet(sock)
            assert h==16 and body==field(b"MQTT")+b"\x04\xc2\x00\x1e"+field(b"fixture-client")+field(b"fixture-user")+field(b"fixture-password"),(h,len(body))
            self.server.events.append("connect");sock.sendall(b"\x20\x02\x00\x00")
            h,body=packet(sock);assert h==0x82 and body[2:]==field(b"owned/+")+b"\x00";self.server.events.append("subscribe")
            sock.sendall(b"\x90\x03"+body[:2]+b"\x00")
            body=field(b"owned/data")+b"\x00\x0d\xffx";message=b"\x31"+bytes([len(body)])+body
            for byte in message:sock.sendall(bytes([byte]));time.sleep(.005)
            h,body=packet(sock);assert h==0x31 and body==field(b"owned/output")+b"\x00p\xff";self.server.events.append("publish-retained")
            h,body=packet(sock);assert h==0xa2 and body[2:]==field(b"owned/+");self.server.events.append("unsubscribe");sock.sendall(b"\xb0\x02"+body[:2])
            assert packet(sock)==(0xc0,b"");self.server.events.append("ping");sock.sendall(b"\xd0\x00")
            assert packet(sock)==(0xe0,b"");self.server.events.append("disconnect")
        except ssl.SSLError:pass # untrusted TLS test
        except BaseException as e:self.server.errors.append(repr(e))
        finally:sock.close()
class Server(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True
with tempfile.TemporaryDirectory(prefix="contour-owned-mqtt-") as tmp:
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI MQTT fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
    try:
        for secure in (False,True):
            with Server(("127.0.0.1",0),Handler) as server:
                server.secure=secure;server.tls=tls;server.events=[];server.errors=[]
                listener=threading.Thread(target=server.serve_forever);listener.start()
                try:
                    args=[str(test),str(server.server_address[1]),"tls" if secure else "plain"]
                    if secure:
                        subprocess.run(args+["reject"],check=True,timeout=20);assert not server.events,"MQTT credentials reached untrusted broker"
                        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
                    subprocess.run(args+["full"],check=True,timeout=45)
                finally:server.shutdown();listener.join()
                assert server.events==["connect","subscribe","publish-retained","unsubscribe","ping","disconnect"],server.events
                assert not server.errors,server.errors
        print("PASS independent plain and TLS MQTT fixtures")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
