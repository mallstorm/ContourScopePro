"""Owned loopback sing-box TUIC, AnyTLS, SOCKS4 and SOCKS4a; never contacts third-party servers."""
import http.server,json,os,pathlib,shutil,socket,socketserver,subprocess,sys,tempfile,threading,time
generator=pathlib.Path(sys.argv[1]).resolve();core=pathlib.Path(sys.argv[2]).resolve()
openssl=shutil.which("openssl")
if not openssl and os.name=="nt":
    candidate=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if candidate.is_file():openssl=str(candidate)
if not openssl:raise RuntimeError("OpenSSL fixture tool unavailable")
def read(s,n):
    buf=b""
    while len(buf)<n:
        b=s.recv(n-len(buf))
        if not b:raise RuntimeError("short SOCKS response")
        buf+=b
    return buf
def cstring(s):
    out=b""
    while len(out)<512:
        b=read(s,1)
        if b==b"\0":return out
        out+=b
    raise RuntimeError("bad SOCKS4 string")
class Web(http.server.BaseHTTPRequestHandler):
    protocol_version="HTTP/1.1"
    def do_GET(self):
        b=b"contour-owned-singbox status: ready.*";self.send_response(200);self.send_header("Content-Length",str(len(b)));self.end_headers();self.wfile.write(b)
    def log_message(self,*a):pass
class Echo(socketserver.BaseRequestHandler):
    def handle(self):self.request[1].sendto(self.request[0],self.client_address)
web=http.server.ThreadingHTTPServer(("127.0.0.1",0),Web)
udp=socketserver.ThreadingUDPServer(("127.0.0.1",0),Echo)
for s in (web,udp):threading.Thread(target=s.serve_forever,daemon=True).start()
class Socks4(socketserver.BaseRequestHandler):
    def handle(self):
        s=self.request;s.settimeout(5)
        head=read(s,8);user=cstring(s);target=head[4:8]
        remote_name=cstring(s) if target[:3]==b"\0\0\0" and target[3]!=0 else None
        if head[:2]!=b"\x04\x01" or int.from_bytes(head[2:4],"big")!=web.server_port or user!=b"fixture-user" or (target!=socket.inet_aton("127.0.0.1") and remote_name!=b"owned.test"):
            s.sendall(b"\x00\x5b"+head[2:]);return
        self.server.request_count+=1
        if remote_name==b"owned.test":self.server.domain_count+=1
        with socket.create_connection(("127.0.0.1",web.server_port),3) as remote:
            s.sendall(b"\x00\x5a"+head[2:]);req=b""
            while b"\r\n\r\n" not in req and len(req)<8192:req+=s.recv(4096)
            remote.sendall(req)
            while True:
                b=remote.recv(4096)
                if not b:break
                s.sendall(b)
class SocksServer(socketserver.ThreadingTCPServer):allow_reuse_address=True;daemon_threads=True
s4=SocksServer(("127.0.0.1",0),Socks4);s4.request_count=0;s4.domain_count=0
threading.Thread(target=s4.serve_forever,daemon=True).start()
def free_port(udp_mode=False):
    with socket.socket(type=socket.SOCK_DGRAM if udp_mode else socket.SOCK_STREAM) as s:s.bind(("127.0.0.1",0));return s.getsockname()[1]
def wait(proc,port):
    for _ in range(100):
        if proc.poll() is not None:raise RuntimeError("Backend exited")
        try:
            with socket.create_connection(("127.0.0.1",port),.2):return
        except OSError:time.sleep(.05)
    raise RuntimeError("Listener missing")
def auth(s):
    s.sendall(b"\x05\x01\x02");assert read(s,2)==b"\x05\x02"
    u=b"contour";pw=b"synthetic-password";s.sendall(bytes([1,len(u)])+u+bytes([len(pw)])+pw);assert read(s,2)==b"\x01\x00"
def start(root,name,cfg,procs):
    log=(root/(name+".log")).open("wb")
    try:
        proc=subprocess.Popen([str(core),"run","-c","stdin"],stdin=subprocess.PIPE,stdout=log,stderr=log);procs.append(proc)
        proc.stdin.write(json.dumps(cfg).encode());proc.stdin.close()
    finally:log.close()
    return proc
with tempfile.TemporaryDirectory(prefix="contour-singbox-") as place:
    root=pathlib.Path(place);subprocess.run([str(generator),"--emit",str(root)],check=True,timeout=20)
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(root/"key.pem"),"-out",str(root/"cert.pem"),"-days","1","-subj","/CN=localhost","-addext","subjectAltName=DNS:localhost","-addext","basicConstraints=critical,CA:TRUE"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=30)
    for name in ("tuic","anytls","socks4","socks4a"):
        procs=[]
        try:
            cfg=json.loads((root/(name+".json")).read_text());local_port=free_port();cfg["inbounds"][0]["listen_port"]=local_port
            out=cfg["outbounds"][1]
            if name in ("tuic","anytls"):
                serverport=free_port(name=="tuic");out["server_port"]=serverport
                out["tls"]["certificate_path"]=str(root/"cert.pem")
                inbound={"type":name,"tag":"owned","listen":"127.0.0.1","listen_port":serverport,"tls":{"enabled":True,"certificate_path":str(root/"cert.pem"),"key_path":str(root/"key.pem")}}
                if name=="tuic":
                    inbound["users"]=[{"name":"fixture","uuid":"12345678-1234-1234-1234-123456789abc","password":"fixture-secret"}];inbound["tls"]["alpn"]=["h3"]
                else:inbound["users"]=[{"name":"fixture","password":"fixture-secret"}]
                server={"log":{"disabled":True},"inbounds":[inbound],"outbounds":[{"type":"direct","tag":"owned-direct"},{"type":"block","tag":"deny"}],"route":{"rules":[{"inbound":["owned"],"ip_cidr":["127.0.0.1/32"],"port":[web.server_port,udp.server_address[1]],"action":"route","outbound":"owned-direct"}],"final":"deny"}}
                srv=start(root,name+"-server",server,procs)
                if name=="tuic":time.sleep(.4);assert srv.poll() is None,"TUIC server exited"
                else:wait(srv,serverport)
            else:out["server_port"]=s4.server_address[1]
            client=start(root,name+"-client",cfg,procs);wait(client,local_port)
            with socket.create_connection(("127.0.0.1",local_port),3) as s:
                s.settimeout(8);auth(s)
                address=bytes([3,len(b"owned.test")])+b"owned.test" if name=="socks4a" else b"\x01"+socket.inet_aton("127.0.0.1")
                s.sendall(b"\x05\x01\x00"+address+web.server_port.to_bytes(2,"big"));r=read(s,4);assert r[1]==0,r
                read(s,{1:6,4:18}.get(r[3],6));s.sendall(b"GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
                response=b""
                while b"contour-owned-singbox" not in response:
                    data=s.recv(4096)
                    if not data:break
                    response+=data
                assert b"contour-owned-singbox" in response,response
            if name in ("tuic","anytls"):
                with socket.create_connection(("127.0.0.1",local_port),3) as ctl,socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as datagram:
                    ctl.settimeout(5);datagram.settimeout(8);datagram.bind(("127.0.0.1",0));auth(ctl)
                    ctl.sendall(b"\x05\x03\x00\x01\x7f\x00\x00\x01"+datagram.getsockname()[1].to_bytes(2,"big"));r=read(ctl,4);assert r[1]==0 and r[3]==1,r
                    relay=read(ctl,6);port=int.from_bytes(relay[-2:],"big");head=b"\x00\x00\x00\x01\x7f\x00\x00\x01"+udp.server_address[1].to_bytes(2,"big")
                    datagram.sendto(head+b"contour-owned-udp",("127.0.0.1",port));echo,_=datagram.recvfrom(4096);assert echo==head+b"contour-owned-udp",echo
                print("PASS",name,"real UDP",flush=True)
            print("PASS",name,"real TCP",flush=True)
        except Exception:
            for log in root.glob(name+"-*.log"):print(log.name,log.read_text(errors="replace")[-1800:])
            raise
        finally:
            for proc in procs:proc.terminate()
            for proc in procs:
                try:proc.wait(5)
                except subprocess.TimeoutExpired:proc.kill();proc.wait()
    assert s4.request_count==2 and s4.domain_count==1,"SOCKS4a name did not reach selected fixture"
    if len(sys.argv)==5:
        subprocess.run([str(pathlib.Path(sys.argv[3]).resolve()),str(pathlib.Path(sys.argv[4]).resolve()),"--singbox",str(s4.server_address[1]),str(web.server_port)],check=True,timeout=40)
        assert s4.request_count==3,"Native supervisor did not reach SOCKS4 fixture"
for s in (web,udp,s4):s.shutdown();s.server_close()
