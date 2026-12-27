"""Owned HTTPS WebDAV fixture, only synthetic files and ephemeral certificate."""
import base64,ctypes,hashlib,http.server,os,pathlib,shutil,ssl,subprocess,sys,tempfile,threading
from xml.sax.saxutils import escape
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if p.is_file():openssl=str(p)
if not openssl:raise RuntimeError("OpenSSL fixture tool unavailable")
class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def send_bytes(self,status,data=b"",ctype="application/octet-stream"):
        self.send_response(status);self.send_header("Content-Length",str(len(data)));self.send_header("Content-Type",ctype);self.end_headers()
        if self.command!="HEAD" and data:self.wfile.write(data)
    def permitted(self):
        if self.headers.get("Authorization")!="Basic "+base64.b64encode(b"fixture:owned-password").decode():
            self.send_response(401);self.send_header("WWW-Authenticate",'Basic realm="owned"');self.send_header("Content-Length","0");self.end_headers();return False
        self.server.requests.append((self.command,self.path))
        if not self.path.startswith("/dav/"):self.send_bytes(403);return False
        return True
    def item(self,path,body,status="200 OK"):
        collection="<D:collection/>" if body is None else "";length="" if body is None else f"<D:getcontentlength>{len(body)}</D:getcontentlength>"
        return f"<D:response><D:href>{escape(path)}</D:href><D:propstat><D:prop><D:resourcetype>{collection}</D:resourcetype>{length}<D:getetag>&quot;owned&quot;</D:getetag></D:prop><D:status>HTTP/1.1 {status}</D:status></D:propstat></D:response>"
    def do_PROPFIND(self):
        if not self.permitted():return
        if self.path!="/dav/" or self.headers.get("Depth")!="1":self.send_bytes(400);return
        n=int(self.headers.get("Content-Length","0"));self.rfile.read(n)
        rows=[self.item("/dav/",None)]
        for p,body in self.server.items.items():rows.append(self.item(p,body))
        rows += [self.item("https://other.invalid/dav/escape.txt",b"x"),self.item("/dav/sub/nested.txt",b"x"),self.item("/dav/%2e%2e/escape.txt",b"x"),self.item("/dav/ignored.txt",b"x","404 Not Found")]
        xml=("<?xml version='1.0' encoding='utf-8'?><D:multistatus xmlns:D='DAV:'>"+''.join(rows)+"</D:multistatus>").encode()
        self.send_bytes(207,xml,"application/xml")
    def do_HEAD(self):
        if not self.permitted():return
        self.send_bytes(200 if self.path in self.server.items else 404)
    def do_GET(self):
        if not self.permitted():return
        data=self.server.items.get(self.path)
        if data is None:self.send_bytes(404);return
        if self.headers.get("If-Match")!='"owned"':self.send_bytes(412);return
        self.send_bytes(200,data)
    def do_PUT(self):
        if not self.permitted():return
        if self.path in self.server.items or self.headers.get("If-None-Match")!="*":self.send_bytes(412);return
        n=int(self.headers.get("Content-Length","0"));self.server.items[self.path]=self.rfile.read(n);self.send_bytes(201)
    def do_MKCOL(self):
        if not self.permitted():return
        if self.path in self.server.items or self.headers.get("If-None-Match")!="*":self.send_bytes(412);return
        self.server.items[self.path]=None;self.send_bytes(201)
    def do_MOVE(self):
        if not self.permitted():return
        dest=self.headers.get("Destination","");prefix=self.server.origin
        if not dest.startswith(prefix+"/dav/") or self.headers.get("Overwrite")!="F" or self.headers.get("If-Match")!='"owned"':self.send_bytes(412);return
        dest=dest[len(prefix):]
        if dest in self.server.items or self.path not in self.server.items:self.send_bytes(412);return
        self.server.items[dest]=self.server.items.pop(self.path);self.send_bytes(201)
    def do_DELETE(self):
        if not self.permitted():return
        if self.path not in self.server.items or self.headers.get("If-Match")!='"owned"':self.send_bytes(412);return
        del self.server.items[self.path];self.send_bytes(204)
class Server(http.server.ThreadingHTTPServer):daemon_threads=False
with tempfile.TemporaryDirectory(prefix="owned-webdav-") as tmp,Server(("127.0.0.1",0),Handler) as server:
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI WebDAV fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest();ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.load_cert_chain(cert,key)
    server.socket=ctx.wrap_socket(server.socket,server_side=True);server.origin=f"https://127.0.0.1:{server.server_port}";server.items={"/dav/a%20b.txt":b"owned-content!","/dav/folder/":None};server.requests=[]
    thread=threading.Thread(target=server.serve_forever);thread.start()
    try:
        subprocess.run([str(test),server.origin+"/dav/",str(root),"reject"],check=True,timeout=20);assert not server.requests
        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
        subprocess.run([str(test),server.origin+"/dav/",str(root),"full"],check=True,timeout=60)
        assert server.items=={"/dav/a%20b.txt":b"owned-content!","/dav/folder/":None},server.items
        assert server.requests.count(("PUT","/dav/upload.txt"))==1
        assert ("MOVE","/dav/upload.txt") in server.requests and ("DELETE","/dav/renamed.txt") in server.requests
        print("PASS owned HTTPS WebDAV request methods, exact bytes, no extra PUT or remote origin")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
        server.shutdown();thread.join()
