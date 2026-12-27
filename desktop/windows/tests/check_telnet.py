"""Owned independent Telnet/raw TCP fixture with optional TLS and split IAC negotiation."""
import ctypes,hashlib,os,pathlib,shutil,socketserver,ssl,subprocess,sys,tempfile,threading,time
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if p.is_file():openssl=str(p)
if not openssl:raise RuntimeError("OpenSSL not available")
def read_exact(sock,n):
    out=b""
    while len(out)<n:
        b=sock.recv(n-len(out))
        if not b:raise EOFError("connection closed")
        out+=b
    return out
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        sock=self.request;sock.settimeout(10)
        try:
            if self.server.secure:sock=self.server.tls.wrap_socket(sock,server_side=True)
            self.server.events.append("connected")
            if self.server.telnet:
                for b in b"\xff\xfb\x01\xff\xfd\x1f":sock.sendall(bytes([b]));time.sleep(.01)
                assert read_exact(sock,6)==b"\xff\xfe\x01\xff\xfc\x1f"
                self.server.events.append("negotiated")
                sock.sendall(b"\xff\xfa\x18\x01\xff\xf0")
            for b in b"\x1b[32mready\x1b[0m!\r\n":sock.sendall(bytes([b]));time.sleep(.005)
            assert read_exact(sock,17)==b"fixture command\r\n"
            self.server.events.append("explicit-send")
            sock.sendall(b"done\r\n")
            self.server.events.append("response")
        except ssl.SSLError:pass
        except BaseException as e:self.server.errors.append(repr(e))
        finally:sock.close()
class Server(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True
with tempfile.TemporaryDirectory(prefix="contour-owned-console-") as tmp:
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI Console fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
    try:
        for secure,mode in ((False,"telnet"),(False,"raw"),(True,"telnet"),(True,"raw")):
            with Server(("127.0.0.1",0),Handler) as server:
                server.secure=secure;server.telnet=mode=="telnet";server.tls=tls;server.events=[];server.errors=[]
                listener=threading.Thread(target=server.serve_forever);listener.start()
                try:
                    args=[str(test),str(server.server_address[1]),"tls" if secure else "plain",mode]
                    if secure and not trusted:
                        subprocess.run(args+["reject"],check=True,timeout=20);assert not server.events,"untrusted console accepted"
                        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
                    subprocess.run(args+["full"],check=True,timeout=45)
                finally:server.shutdown();listener.join()
                assert server.events==["connected"]+(["negotiated"] if mode=="telnet" else [])+["explicit-send","response"],server.events
                assert not server.errors,server.errors
        print("PASS independent plain/TLS Telnet and raw TCP fixtures")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
