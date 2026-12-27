"""Owned WireGuard userspace TCP and UDP fixture; no OS routes or third-party packets."""
import http.server,json,pathlib,socket,socketserver,subprocess,sys,tempfile,threading,time
generator=pathlib.Path(sys.argv[1]).resolve();xray=pathlib.Path(sys.argv[2]).resolve()
def keys():
    rows=subprocess.check_output([str(xray),"wg"],text=True,timeout=10).splitlines()
    found={r.split(":",1)[0].strip():r.split(":",1)[1].strip() for r in rows if ":" in r}
    return found["PrivateKey"],found["Password (PublicKey)"]
def free_port(udp=False):
    with socket.socket(type=socket.SOCK_DGRAM if udp else socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1",0));return s.getsockname()[1]
class HTTP(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body=b"contour-owned-wireguard-http";self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body)
    def log_message(self,*a):pass
class Echo(socketserver.BaseRequestHandler):
    def handle(self):self.request[1].sendto(self.request[0],self.client_address)
web=http.server.ThreadingHTTPServer(("127.0.0.1",0),HTTP);udp=socketserver.ThreadingUDPServer(("127.0.0.1",0),Echo)
for s in (web,udp):threading.Thread(target=s.serve_forever,daemon=True).start()
def read(sock,n):
    buf=b""
    while len(buf)<n:
        b=sock.recv(n-len(buf))
        if not b:raise RuntimeError("SOCKS connection closed")
        buf+=b
    return buf
def authenticate(sock):
    sock.sendall(b"\x05\x01\x02");assert read(sock,2)==b"\x05\x02"
    user=b"contour";pw=b"synthetic-password";sock.sendall(bytes([1,len(user)])+user+bytes([len(pw)])+pw);assert read(sock,2)==b"\x01\x00"
def wait_listener(proc,port):
    for _ in range(100):
        if proc.poll() is not None:raise RuntimeError("WireGuard core exited")
        try:
            with socket.create_connection(("127.0.0.1",port),.2):return
        except OSError:time.sleep(.05)
    raise RuntimeError("SOCKS listener missing")
with tempfile.TemporaryDirectory(prefix="contour-wg-") as place:
    root=pathlib.Path(place);client_private,client_public=keys();server_private,server_public=keys()
    server_port,local_port=free_port(True),free_port()
    allowed="198.18.0.42/32"
    # Only a reserved lab address is carried inside the encrypted tunnel. The
    # server maps two exact routes to owned loopback sockets and denies all else.
    ini=f"""[Interface]
PrivateKey = {client_private}
Address = 10.207.0.2/32
MTU = 1420
[Peer]
PublicKey = {server_public}
AllowedIPs = {allowed}
Endpoint = 127.0.0.1:{server_port}
PersistentKeepalive = 0
"""
    (root/"fixture.conf").write_text(ini)
    subprocess.run([str(generator),"--emit-wg",str(root/"fixture.conf"),str(root/"client.json")],check=True,timeout=15)
    client=json.loads((root/"client.json").read_text());client["inbounds"][0]["port"]=local_port
    client["inbounds"][0]["settings"]["udp"]=True;client["inbounds"][0]["settings"]["ip"]="127.0.0.1"
    def redirect(tag,network,port):
        return {"tag":tag,"protocol":"freedom","settings":{"redirect":f"127.0.0.1:{port}","firewall":[{"action":"allow","network":network,"ip":["127.0.0.1/32"],"port":str(port)},{"action":"allow","network":network,"ip":[allowed]},{"action":"block","delay":"0"}]}}
    server={"log":{"loglevel":"warning"},"inbounds":[{"tag":"wg","listen":"127.0.0.1","port":server_port,"protocol":"wireguard","settings":{"secretKey":server_private,"address":["10.207.0.1"],"noKernelTun":True,"mtu":1420,"peers":[{"publicKey":client_public,"allowedIPs":["10.207.0.2/32"]}]}}],
            "outbounds":[{"tag":"deny","protocol":"blackhole"},redirect("web","tcp",web.server_port),redirect("echo","udp",udp.server_address[1])],
            "routing":{"domainStrategy":"AsIs","rules":[{"type":"field","inboundTag":["wg"],"network":"tcp","ip":[allowed],"port":"80","outboundTag":"web"},{"type":"field","inboundTag":["wg"],"network":"udp","ip":[allowed],"port":"9000","outboundTag":"echo"}]}}
    ps=[]
    try:
        for name,cfg in (("server",server),("client",client)):
            path=root/(name+".json");path.write_text(json.dumps(cfg));subprocess.run([str(xray),"run","-test","-config",str(path)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=10)
            with (root/(name+".log")).open("wb") as log:proc=subprocess.Popen([str(xray),"run","-config",str(path)],stdout=log,stderr=log);ps.append(proc)
            if name=="server":
                time.sleep(.4)
                if proc.poll() is not None:raise RuntimeError("WG inbound failed to start")
            else:wait_listener(proc,local_port)
        target=socket.inet_aton("198.18.0.42")
        with socket.create_connection(("127.0.0.1",local_port),3) as sock:
            sock.settimeout(10);authenticate(sock);sock.sendall(b"\x05\x01\x00\x01"+target+(80).to_bytes(2,"big"));reply=read(sock,4);assert reply[1]==0,reply
            read(sock,{1:6,4:18}.get(reply[3],6));sock.sendall(b"GET / HTTP/1.1\r\nHost: owned-fixture\r\nConnection: close\r\n\r\n")
            response=b""
            while b"contour-owned-wireguard-http" not in response:
                chunk=sock.recv(4096)
                if not chunk:break
                response+=chunk
            assert b"HTTP/1.0 200" in response and b"contour-owned-wireguard-http" in response,response
        with socket.create_connection(("127.0.0.1",local_port),3) as control,socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as datagram:
            control.settimeout(5);datagram.settimeout(10);datagram.bind(("127.0.0.1",0));authenticate(control)
            control.sendall(b"\x05\x03\x00\x01\x7f\x00\x00\x01"+datagram.getsockname()[1].to_bytes(2,"big"));r=read(control,4);assert r[1]==0 and r[3]==1,r
            relay=read(control,6);relay_port=int.from_bytes(relay[-2:],"big")
            header=b"\x00\x00\x00\x01"+target+(9000).to_bytes(2,"big");payload=b"contour-owned-wireguard-udp"
            datagram.sendto(header+payload,("127.0.0.1",relay_port));echo,_=datagram.recvfrom(4096);assert echo==header+payload,echo
        print("PASS actual WireGuard encrypted TCP and UDP userspace with owned endpoints",flush=True)
    except Exception:
        # Do not print config or generated keys. Logs are limited to synthetic fixture.
        for log in root.glob("*.log"):print(log.name,log.read_text(errors="replace")[-1200:])
        raise
    finally:
        for p in ps:p.terminate()
        for p in ps:
            try:p.wait(5)
            except subprocess.TimeoutExpired:p.kill();p.wait()
        for s in (web,udp):s.shutdown();s.server_close()
