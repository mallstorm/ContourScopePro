"""Independent owned RFC-style passive FTP/FTPS fixture using Python sockets.
No external server, account, remote execution or non-local data channels."""
import ctypes,hashlib,os,pathlib,shutil,socket,socketserver,ssl,subprocess,sys,tempfile,threading
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if p.is_file():openssl=str(p)
if not openssl:raise RuntimeError("OpenSSL not available")
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        sock=self.request;sock.settimeout(8);mode=self.server.mode;secured=False;protected=False;pasv=None;cwd="/";rename_from=None;reader=None
        def put(text):sock.sendall((text+"\r\n").encode("utf-8"))
        def tls_wrap():
            nonlocal sock,reader,secured
            if reader:reader.close();reader=None
            sock=self.server.tls.wrap_socket(sock,server_side=True);sock.settimeout(8);secured=True;reader=sock.makefile("rb")
        def path(arg):
            raw=arg if arg.startswith("/") else cwd.rstrip("/")+"/"+arg
            if not raw.startswith("/") or "\x00" in raw or any(part==".." for part in raw.split("/")):raise ValueError("unsafe fixture path")
            return raw.rstrip("/") or "/"
        def open_data():
            nonlocal pasv
            assert pasv is not None
            d,_=pasv.accept();pasv.close();pasv=None;d.settimeout(8)
            if mode!="plain":
                assert protected and secured
                d=self.server.tls.wrap_socket(d,server_side=True)
                with self.server.lock:self.server.tls_data+=1
            return d
        def close_data(d):
            if protected:
                try:d=d.unwrap()
                except (OSError,ssl.SSLError):pass
            d.close()
        try:
            if mode=="implicit":tls_wrap()
            else:reader=sock.makefile("rb")
            put("220 Owned synthetic FTP fixture")
            while True:
                data=reader.readline(8192)
                if not data:return
                line=data.decode("utf-8").rstrip("\r\n");cmd,_,arg=line.partition(" ");cmd=cmd.upper()
                if cmd=="AUTH":
                    assert mode=="explicit" and arg.upper()=="TLS";put("234 Proceed with TLS");tls_wrap();continue
                if cmd=="PBSZ":put("200 PBSZ=0");continue
                if cmd=="PROT":
                    assert arg=="P" and secured;protected=True;put("200 Private data required");continue
                if cmd=="USER":
                    assert mode=="plain" or secured
                    with self.server.lock:self.server.users+=1
                    assert arg=="fixture-user";put("331 Password required");continue
                if cmd=="PASS":assert arg=="owned-password";put("230 Logged in");continue
                if cmd=="SYST":put("215 UNIX Type: L8");continue
                if cmd=="FEAT":
                    sock.sendall(b"211-Features\r\n EPSV\r\n MLSD\r\n SIZE\r\n UTF8\r\n211 End\r\n");continue
                if cmd in ("OPTS","TYPE","NOOP"):put("200 OK");continue
                if cmd=="PWD":put('257 "'+cwd+'" current directory');continue
                if cmd=="CWD":
                    p=path(arg)
                    with self.server.lock:ok=p in self.server.items and self.server.items[p] is None
                    if ok:cwd=p;put("250 CWD confirmed")
                    else:put("550 Missing directory")
                    continue
                if cmd in ("EPSV","PASV"):
                    if pasv:pasv.close()
                    pasv=socket.socket();pasv.bind(("127.0.0.1",0));pasv.listen(1);pasv.settimeout(8);port=pasv.getsockname()[1]
                    put(f"229 Entering Extended Passive Mode (|||{port}|)" if cmd=="EPSV" else f"227 Entering Passive Mode (127,0,0,1,{port//256},{port%256})");continue
                if cmd in ("MLSD","LIST"):
                    if cmd!="MLSD":put("502 Only MLSD fixture");continue
                    parent=path(arg) if arg else cwd;prefix=parent.rstrip("/")+"/";rows=["type=cdir; .","type=pdir; .."]
                    with self.server.lock:
                        for p,body in sorted(self.server.items.items()):
                            if p==parent or not p.startswith(prefix):continue
                            name=p[len(prefix):]
                            if not name or "/" in name:continue
                            rows.append(("type=dir;" if body is None else f"type=file;size={len(body)};")+" "+name)
                    put("150 Opening listing data connection");d=open_data();d.sendall(("\r\n".join(rows)+"\r\n").encode());close_data(d);put("226 Listing complete");continue
                if cmd=="SIZE":
                    p=path(arg)
                    with self.server.lock:body=self.server.items.get(p)
                    if isinstance(body,bytes):put("213 "+str(len(body)))
                    else:put("550 Missing")
                    continue
                if cmd=="MDTM":put("213 20261227000000");continue
                if cmd=="RETR":
                    p=path(arg)
                    with self.server.lock:body=self.server.items.get(p)
                    if not isinstance(body,bytes):put("550 Missing");continue
                    put("150 Opening file data");d=open_data();d.sendall(body);close_data(d);put("226 Transfer complete");continue
                if cmd=="STOR":
                    p=path(arg)
                    assert p.startswith("/.contour-ftp-"),p
                    with self.server.lock:assert p not in self.server.items
                    put("150 Opening upload data");d=open_data();parts=[]
                    while True:
                        block=d.recv(65536)
                        if not block:break
                        parts.append(block)
                    close_data(d)
                    with self.server.lock:self.server.items[p]=b"".join(parts);self.server.stores+=1
                    put("226 Stored");continue
                if cmd=="RNFR":
                    p=path(arg)
                    with self.server.lock:ok=p in self.server.items
                    if ok:rename_from=p;put("350 Ready for destination")
                    else:put("550 Missing")
                    continue
                if cmd=="RNTO":
                    p=path(arg)
                    with self.server.lock:
                        ok=rename_from in self.server.items and p not in self.server.items
                        if ok:self.server.items[p]=self.server.items.pop(rename_from)
                    rename_from=None;put("250 Renamed" if ok else "553 Exists or missing");continue
                if cmd=="MKD":
                    p=path(arg)
                    with self.server.lock:
                        ok=p not in self.server.items
                        if ok:self.server.items[p]=None
                    put('257 "'+p+'" created' if ok else "550 Exists");continue
                if cmd in ("DELE","RMD"):
                    p=path(arg)
                    with self.server.lock:
                        ok=p in self.server.items and ((cmd=="RMD" and self.server.items[p] is None) or (cmd=="DELE" and isinstance(self.server.items[p],bytes)))
                        if ok:del self.server.items[p]
                    put("250 Deleted" if ok else "550 Missing");continue
                if cmd=="QUIT":put("221 Goodbye");return
                put("502 Unsupported command")
        except (ssl.SSLError,ConnectionError,TimeoutError):return
        except BaseException as e:
            with self.server.lock:self.server.errors.append(repr(e))
            raise
        finally:
            if reader:reader.close()
            if pasv:pasv.close()
            sock.close()
class Server(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True
with tempfile.TemporaryDirectory(prefix="contour-owned-ftp-") as tmp:
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI FTPS fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
    try:
        for mode in ("plain","explicit","implicit"):
            local=root/mode;local.mkdir()
            with Server(("127.0.0.1",0),Handler) as server:
                server.mode=mode;server.tls=tls;server.items={"/":None,"/a b.txt":b"owned ftp bytes","/folder":None}
                server.lock=threading.Lock();server.errors=[];server.users=server.stores=server.tls_data=0
                listener=threading.Thread(target=server.serve_forever);listener.start()
                try:
                    if mode=="explicit":
                        subprocess.run([str(test),str(server.server_address[1]),str(local),mode,"reject"],check=True,timeout=30)
                        assert server.users==0,"credentials sent before untrusted cert rejection"
                        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
                    subprocess.run([str(test),str(server.server_address[1]),str(local),mode,"full"],check=True,timeout=100)
                    assert not server.errors,server.errors
                    assert server.items=={"/":None,"/a b.txt":b"owned ftp bytes","/folder":None},server.items
                    assert server.stores==1
                    if mode!="plain":assert server.tls_data>0,"no encrypted data channel"
                finally:server.shutdown();listener.join()
        print("PASS owned plain FTP and explicit/implicit FTPS control and data channels")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
