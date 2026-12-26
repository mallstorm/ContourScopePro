"""Real Xray primary/reserve behavior with owned SOCKS responders; no public requests."""
import json,pathlib,socket,socketserver,subprocess,sys,tempfile,threading,time
generator=pathlib.Path(sys.argv[1]).resolve()
xray=pathlib.Path(sys.argv[2]).resolve()
def take(sock,n):
    data=b""
    while len(data)<n:
        block=sock.recv(n-len(data))
        if not block:raise OSError("closed")
        data+=block
    return data
def addr(sock,kind):
    if kind==3:return take(sock,take(sock,1)[0]).decode("ascii")
    if kind==1:return socket.inet_ntoa(take(sock,4))
    if kind==4:return socket.inet_ntop(socket.AF_INET6,take(sock,16))
    raise OSError("address type")
class Backend(socketserver.BaseRequestHandler):
    def handle(self):
        s=self.request;s.settimeout(3)
        try:
            v,n=take(s,2);methods=take(s,n)
            if v!=5 or 0 not in methods:return
            s.sendall(b"\x05\x00")
            version,command,zero,kind=take(s,4);host=addr(s,kind);port=int.from_bytes(take(s,2),"big")
            self.server.calls+=1
            if version!=5 or command!=1 or zero!=0 or host not in ("probe.contour.invalid","route.contour.invalid") or port!=80 or not self.server.online:
                s.sendall(b"\x05\x01\x00\x01\x00\x00\x00\x00\x00\x00");return
            s.sendall(b"\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00")
            req=b""
            while b"\r\n\r\n" not in req and len(req)<8192:
                block=s.recv(2048)
                if not block:return
                req+=block
            if host=="probe.contour.invalid" and b"GET /health " in req:
                self.server.probes+=1
                time.sleep(self.server.delay)
                s.sendall(b"HTTP/1.1 204 No Content\r\nConnection: close\r\nContent-Length: 0\r\n\r\n")
            elif host=="route.contour.invalid" and b"GET /data " in req:
                self.server.data+=1
                body=self.server.label.encode()
                s.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: "+str(len(body)).encode()+b"\r\nConnection: close\r\n\r\n"+body)
        except (OSError,UnicodeError):pass
class Server(socketserver.ThreadingTCPServer):
    daemon_threads=True
def backend(label,delay):
    s=Server(("127.0.0.1",0),Backend);s.online=True;s.label=label;s.delay=delay;s.calls=s.data=s.probes=0
    threading.Thread(target=s.serve_forever,daemon=True).start()
    return s
def free_port():
    with socket.socket() as s:s.bind(("127.0.0.1",0));return s.getsockname()[1]
def query(port):
    try:
        with socket.create_connection(("127.0.0.1",port),timeout=1.5) as s:
            s.settimeout(1.5);s.sendall(b"\x05\x01\x00")
            if take(s,2)!=b"\x05\x00":return None
            host=b"route.contour.invalid"
            s.sendall(b"\x05\x01\x00\x03"+bytes([len(host)])+host+b"\x00\x50")
            v,code,zero,kind=take(s,4);addr(s,kind);take(s,2)
            if v!=5 or code!=0:return None
            s.sendall(b"GET /data HTTP/1.1\r\nHost: route.contour.invalid\r\nConnection: close\r\n\r\n")
            response=b""
            while len(response)<8192:
                b=s.recv(2048)
                if not b:break
                response+=b
            return response.split(b"\r\n\r\n",1)[-1].decode() if b"200 OK\r\n" in response else None
    except OSError:return None
def wait_result(expected,port,seconds=15):
    until=time.monotonic()+seconds
    while time.monotonic()<until:
        if query(port)==expected:return
        time.sleep(.2)
    raise AssertionError(f"Route did not select {expected}")
primary=backend("PRIMARY",.12);reserve=backend("RESERVE",.01);canary=backend("CANARY",0)
try:
    with tempfile.TemporaryDirectory(prefix="contour-real-reserve-") as d:
        root=pathlib.Path(d);path=root/"tunnel.json"
        subprocess.run([str(generator),"--emit-reserves",str(path)],check=True,timeout=15)
        check=subprocess.run([str(xray),"run","-test","-config",str(path)],capture_output=True,text=True,encoding="utf-8",errors="replace",timeout=15)
        assert check.returncode==0 and "Configuration OK" in check.stdout,check.stdout+check.stderr
        config=json.loads(path.read_text(encoding="utf-8"))
        # Keep actual generated routing/outbound/balancer rules. Only replace TUN
        # ingress with owned loopback SOCKS and substitute fixture endpoint/interval.
        port=free_port()
        config["inbounds"]=[{"tag":"tun","listen":"127.0.0.1","port":port,"protocol":"socks","settings":{"auth":"noauth","udp":False}}]
        config.pop("dns",None)
        config["observatory"]["probeURL"]="http://probe.contour.invalid/health"
        config["observatory"]["probeInterval"]="1s"
        config["log"]={"loglevel":"info"}
        for outbound in config["outbounds"]:
            tag=outbound.get("tag","")
            if tag=="observed-app-1-primary":outbound["settings"]["port"]=primary.server_address[1]
            elif tag=="observed-app-1-reserve-1":outbound["settings"]["port"]=reserve.server_address[1]
            elif tag=="default-exit":outbound["settings"]["port"]=canary.server_address[1]
            elif tag=="dns-exit":outbound["settings"]["port"]=primary.server_address[1]
        local=root/"local.json";local.write_text(json.dumps(config),encoding="utf-8")
        log=root/"xray.log"
        with log.open("wb") as stream:
            p=subprocess.Popen([str(xray),"run","-config",str(local)],stdout=stream,stderr=subprocess.STDOUT)
            try:
                deadline=time.monotonic()+15
                while (primary.probes==0 or reserve.probes==0) and time.monotonic()<deadline:
                    assert p.poll() is None,"Xray exited before observations";time.sleep(.1)
                assert primary.probes and reserve.probes,"No real health probes through both SOCKS servers"
                wait_result("PRIMARY",port)
                primary.online=False
                wait_result("RESERVE",port)
                primary.online=True
                wait_result("PRIMARY",port)
                primary.online=reserve.online=False
                # Allow at least two observation intervals before verifying no route.
                time.sleep(3)
                for _ in range(3):assert query(port) is None,"Unhealthy routes fell back to another exit"
                assert canary.calls==0,"Route group escaped to unrelated default outbound"
                print("PASS real Xray observes two SOCKS servers, prefers primary, fails over, recovers primary and denies when both fail")
            except Exception:
                stream.flush();print(log.read_text(encoding="utf-8",errors="replace")[-10000:],file=sys.stderr);raise
            finally:
                p.terminate()
                try:p.wait(timeout=5)
                except subprocess.TimeoutExpired:p.kill();p.wait(timeout=5)
        # Test evidence is printed promptly by CTest on failure, not sensitive.
except Exception:
    raise
finally:
    for s in (primary,reserve,canary):s.shutdown();s.server_close()
