"""Real authenticated stable local SOCKS5 pool with owned backends; no public requests."""
import json,pathlib,socket,socketserver,subprocess,sys,tempfile,threading,time,queue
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
            version=take(s,1)[0]
            if version==5:
                n=take(s,1)[0];methods=take(s,n)
                if 0 not in methods:return
                s.sendall(b"\x05\x00")
                version,command,zero,kind=take(s,4);host=addr(s,kind);port=int.from_bytes(take(s,2),"big")
                reject=b"\x05\x01\x00\x01\x00\x00\x00\x00\x00\x00";accept=b"\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00"
                valid=version==5 and command==1 and zero==0
            elif version==4:
                command=take(s,1)[0];port=int.from_bytes(take(s,2),"big");ip=take(s,4)
                def terminated():
                    buf=b""
                    while len(buf)<256:
                        x=take(s,1)
                        if x==b"\x00":return buf
                        buf+=x
                    raise OSError("SOCKS4 field too long")
                _user=terminated();host=terminated().decode("ascii") if ip[:3]==b"\x00\x00\x00" and ip[3]!=0 else socket.inet_ntoa(ip)
                reject=b"\x00\x5b\x00\x00\x00\x00\x00\x00";accept=b"\x00\x5a\x00\x00\x00\x00\x00\x00";valid=command==1
            else:return
            self.server.calls+=1
            if not valid or host not in ("probe.contour.invalid","route.contour.invalid") or port!=80 or not self.server.online:
                s.sendall(reject);return
            s.sendall(accept)
            req=b""
            while b"\r\n\r\n" not in req and len(req)<8192:
                block=s.recv(2048)
                if not block:return
                req+=block
            if host=="probe.contour.invalid" and b"GET /health " in req:
                self.server.probes+=1
                time.sleep(self.server.delay)
                s.sendall(b"HTTP/1.1 204 No Content\r\nConnection: close\r\nContent-Length: 0\r\n\r\n")
            elif host=="route.contour.invalid" and b"GET /hold " in req:
                self.server.data+=1
                s.settimeout(18);s.sendall((self.server.label+"\n").encode())
                if take(s,5)==b"CHECK":s.sendall((self.server.label+"\n").encode())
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
def query(port, valid=True, password=None):
    try:
        with socket.create_connection(("127.0.0.1",port),timeout=1.5) as s:
            s.settimeout(1.5);s.sendall(b"\x05\x01\x02")
            if take(s,2)!=b"\x05\x02":return None
            user=b"contour";password=(password or b"synthetic-pool-password") if valid else b"wrong-password"
            s.sendall(b"\x01"+bytes([len(user)])+user+bytes([len(password)])+password)
            if take(s,2)!=b"\x01\x00":return None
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
def open_hold(port,password):
    s=socket.create_connection(("127.0.0.1",port),timeout=2)
    try:
        s.settimeout(2);s.sendall(b"\x05\x01\x02");assert take(s,2)==b"\x05\x02"
        user=b"contour";s.sendall(b"\x01"+bytes([len(user)])+user+bytes([len(password)])+password);assert take(s,2)==b"\x01\x00"
        host=b"route.contour.invalid";s.sendall(b"\x05\x01\x00\x03"+bytes([len(host)])+host+b"\x00\x50")
        v,code,zero,kind=take(s,4);addr(s,kind);take(s,2);assert v==5 and code==0
        s.sendall(b"GET /hold HTTP/1.1\r\nHost: route.contour.invalid\r\n\r\n")
        first=b""
        while not first.endswith(b"\n") and len(first)<16:first+=take(s,1)
        assert first in (b"PRIMARY\n",b"RESERVE\n")
        return s,first
    except:
        s.close();raise
def wait_result(expected,port,seconds=15):
    until=time.monotonic()+seconds
    while time.monotonic()<until:
        if query(port)==expected:return
        time.sleep(.2)
    raise AssertionError(f"Route did not select {expected}")
primary=backend("PRIMARY",.12);reserve=backend("RESERVE",.01)
try:
    with tempfile.TemporaryDirectory(prefix="contour-real-reserve-") as d:
        root=pathlib.Path(d);path=root/"tunnel.json"
        subprocess.run([str(generator),"--emit-pool",str(path)],check=True,timeout=15)
        check=subprocess.run([str(xray),"run","-test","-config",str(path)],capture_output=True,text=True,encoding="utf-8",errors="replace",timeout=15)
        assert check.returncode==0 and "Configuration OK" in check.stdout,check.stdout+check.stderr
        config=json.loads(path.read_text(encoding="utf-8"))
        # Preserve generated authentication, listener, rules and balancers.
        # Only substitute owned endpoint/ports and shorter observation interval.
        port=free_port()
        config["inbounds"][0]["port"]=port
        config["observatory"]["probeURL"]="http://probe.contour.invalid/health"
        config["observatory"]["probeInterval"]="1s"
        config["log"]={"loglevel":"info"}
        for outbound in config["outbounds"]:
            tag=outbound.get("tag","")
            if tag=="pool-observed-primary":outbound["settings"]["port"]=primary.server_address[1]
            elif tag=="pool-observed-reserve-1":outbound["settings"]["port"]=reserve.server_address[1]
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
                before=primary.data+reserve.data;assert query(port,False) is None and primary.data+reserve.data==before,"Invalid local credentials passed"
                primary.online=False
                wait_result("RESERVE",port)
                primary.online=True
                wait_result("PRIMARY",port)
                primary.online=reserve.online=False
                # Allow at least two observation intervals before verifying no route.
                time.sleep(3)
                for _ in range(3):assert query(port) is None,"Unhealthy routes fell back to another exit"
                print("PASS real Xray observes two SOCKS servers, prefers primary, fails over, recovers primary and denies when both fail")
            except Exception:
                stream.flush();print(log.read_text(encoding="utf-8",errors="replace")[-10000:],file=sys.stderr);raise
            finally:
                p.terminate()
                try:p.wait(timeout=5)
                except subprocess.TimeoutExpired:p.kill();p.wait(timeout=5)
        # Test evidence is printed promptly by CTest on failure, not sensitive.
        # Native wrapper: keep the exact authenticated listener binding throughout
        # primary failure/recovery, including a real SOCKS4a sing-box reserve bridge. 
        if len(sys.argv)>3:
            native=pathlib.Path(sys.argv[3]).resolve()
            for mode in ("--xray","--alternate","--rotate","--rotate-alternate","--score","--score-alternate"):
                primary.online=reserve.online=True;primary.delay=.45 if mode.startswith("--score") else .12;initial_probe=(primary.probes,reserve.probes)
                helper=subprocess.Popen([str(native),str(xray),str(primary.server_address[1]),str(reserve.server_address[1]),mode],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
                lines=queue.Queue()
                def read_lines(proc=helper,dest=lines):
                    for line in proc.stdout:dest.put(line.strip())
                    dest.put("EOF")
                threading.Thread(target=read_lines,daemon=True).start()
                def expect(label):
                    deadline=time.monotonic()+22
                    while time.monotonic()<deadline:
                        helper.stdin.write(label+"\n");helper.stdin.flush()
                        result=lines.get(timeout=12)
                        if result=="MATCH":return
                        assert result=="MISS","Native pool failed: "+result
                        time.sleep(.25)
                    raise AssertionError("Native stable pool did not select "+label)
                def expect_rating(preferred,primary_alive,reserve_alive):
                    # Xray's live fallback can carry PRIMARY before the independent score selector
                    # has sampled the reserve failure. Require the actual selected ordinal and
                    # both latest observations before changing the fixture network state again.
                    deadline=time.monotonic()+22;last=[]
                    while time.monotonic()<deadline:
                        helper.stdin.write("RATING\n");helper.stdin.flush();last=lines.get(timeout=5).split()
                        assert len(last)==8 and last[0]=="RATING","Invalid native rating observation: "+str(last)
                        if last[1]==str(preferred) and last[6:]==[str(int(primary_alive)),str(int(reserve_alive))]:
                            assert int(last[2])>0 and int(last[3])>0 and int(last[4])>0 and int(last[5])>0,"Both profiles must have been observed"
                            return last
                        time.sleep(.2)
                    raise AssertionError("Native rating state did not reach "+str((preferred,primary_alive,reserve_alive))+"; last "+str(last))
                try:
                    ready=lines.get(timeout=25)
                    if mode.startswith(("--rotate","--score")):
                        parts=ready.split();assert len(parts)==3 and parts[0]=="READY","Native rotation listener not confirmed"
                        rotation_port=int(parts[1]);rotation_password=parts[2].encode("ascii")
                    else:assert ready=="READY","Native listener not confirmed"
                    deadline=time.monotonic()+15
                    while (primary.probes<=initial_probe[0] or reserve.probes<=initial_probe[1]) and time.monotonic()<deadline:time.sleep(.1)
                    assert primary.probes>initial_probe[0] and reserve.probes>initial_probe[1],"Native pool has no real health probes"
                    if mode.startswith("--rotate"):
                        seen=set();deadline=time.monotonic()+17
                        while time.monotonic()<deadline and seen!={"PRIMARY","RESERVE"}:
                            result=query(rotation_port,password=rotation_password)
                            if result:seen.add(result)
                            time.sleep(.25)
                        assert seen=={"PRIMARY","RESERVE"},"Timed rotation did not traverse both actual owned exits"
                        before=primary.data+reserve.data;assert query(rotation_port,False) is None and primary.data+reserve.data==before,"Bad rotation password reached backend"
                        held,first=open_hold(rotation_port,rotation_password)
                        with held:
                            time.sleep(5.3);held.sendall(b"CHECK");assert take(held,len(first))==first,"Established stream moved across timer boundary"
                    if mode.startswith("--score"):
                        expect("RESERVE");expect_rating(1,True,True)
                        reserve.online=False;expect("PRIMARY");down=expect_rating(0,True,False)
                        reserve.online=True
                        recovered=expect_rating(0,True,True)
                        assert int(recovered[3])>int(down[3]),"Reserve recovery was not independently remeasured"
                        expect("PRIMARY")
                    else:
                        expect("PRIMARY");primary.online=False;expect("RESERVE");primary.online=True;expect("PRIMARY")
                    primary.online=reserve.online=False;time.sleep(3);expect("BLOCKED")
                    if mode.startswith("--score"):expect_rating("-",False,False)
                    helper.stdin.write("STOP\n");helper.stdin.flush()
                    assert lines.get(timeout=10)=="STOPPED";helper.wait(timeout=10);assert helper.returncode==0
                    if mode.startswith(("--rotate","--score")):assert query(rotation_port,password=rotation_password) is None,"Rotation front survived stop"
                    print("PASS native stable authenticated pool including "+mode+" reserve")
                finally:
                    if helper.poll() is None:helper.terminate();helper.wait(timeout=10)

except Exception:
    raise
finally:
    for s in (primary,reserve):s.shutdown();s.server_close()

