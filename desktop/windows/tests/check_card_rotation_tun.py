"""Full owned TUN per-card stable TCP rotation and rating. Hosted disposable CI only."""
import ctypes,json,os,pathlib,queue,shutil,socket,socketserver,subprocess,sys,tempfile,threading,time,uuid
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or os.environ.get("RUNNER_ENVIRONMENT")!="github-hosted" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable hosted elevated Windows CI");sys.exit(77)
core,client,supervisor=map(lambda v:pathlib.Path(v).resolve(),sys.argv[1:4])
TARGET="198.18.100.2";PORT=18081

def take(s,n):
    data=b""
    while len(data)<n:
        b=s.recv(n-len(data))
        if not b:raise OSError("closed")
        data+=b
    return data

class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        s=self.request;s.settimeout(4)
        try:
            if take(s,1)!=b"\x05":return
            if 0 not in take(s,take(s,1)[0]):return
            s.sendall(b"\x05\x00")
            version,cmd,zero,kind=take(s,4)
            if kind==1:host=socket.inet_ntoa(take(s,4))
            elif kind==3:host=take(s,take(s,1)[0]).decode("ascii")
            elif kind==4:host=socket.inet_ntop(socket.AF_INET6,take(s,16))
            else:return
            port=int.from_bytes(take(s,2),"big")
            if version!=5 or cmd!=1 or zero or not self.server.online or (host,port) not in [(TARGET,PORT),("probe.contour.invalid",80)]:
                s.sendall(b"\x05\x01\x00\x01"+b"\x00"*6);return
            s.sendall(b"\x05\x00\x00\x01"+b"\x00"*6)
            req=b""
            while b"\r\n\r\n" not in req and len(req)<8192:
                b=s.recv(2048)
                if not b:return
                req+=b
            if host=="probe.contour.invalid" and b"GET /health " in req:
                self.server.probes+=1
                time.sleep(self.server.delay)
                s.sendall(b"HTTP/1.1 204 No Content\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
            elif host==TARGET and b"GET /fixture " in req:
                self.server.data+=1
                body=b"contour-tun-owned-fixture"
                s.sendall(b"HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body)
        except (OSError,UnicodeError):pass

class Backend(socketserver.ThreadingTCPServer):
    daemon_threads=True
    def __init__(self,delay):
        super().__init__(("127.0.0.1",0),Handler)
        self.delay=delay;self.online=True;self.probes=self.data=0
        threading.Thread(target=self.serve_forever,daemon=True).start()

def exercise(mode):
    with tempfile.TemporaryDirectory(prefix="contour-card-pool-tun-") as tmp, Backend(.7) as a,Backend(.02) as b:
        root=pathlib.Path(tmp);allowed=root/"allowed.exe";denied=root/"denied.exe"
        shutil.copy2(client,allowed);shutil.copy2(client,denied)
        guid=str(uuid.uuid4());log=root/"xray.log"
        proc=subprocess.Popen([str(supervisor),str(core),"ContourLabFull-"+guid[:8],guid,str(allowed),str(denied),str(a.server_address[1]),"https://127.0.0.1:18480/dns-query",str(log),mode,str(b.server_address[1])],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,bufsize=1)
        q=queue.Queue();lines=[]
        def read():
            try:
                for line in proc.stdout:line=line.strip();lines.append(line);q.put(line)
            finally:q.put(None)
        reader=threading.Thread(target=read);reader.start()
        def receipts():
            found=[]
            for line in list(lines):
                if not line.startswith("POOL "):continue
                item=json.loads(line[5:])[0]
                assert set(item)=={"cards","seconds","score","count","preferred","ratings"} and item["cards"]==["fixture-card"] and item["count"]==2,"Unexpected telemetry shape"
                found.append(item)
            return found
        def wait_receipt(test,seconds=4):
            until=time.monotonic()+seconds
            while time.monotonic()<until:
                if test(receipts()):return
                time.sleep(.1)
            raise RuntimeError("Missing actual pool observation: "+str(receipts()))
        def query(client_path=allowed,udp=False):
            args=[str(client_path),TARGET,str(PORT)]+(["udp"] if udp else [])
            return subprocess.run(args,capture_output=True,text=True,timeout=11).returncode
        def until(test,seconds):
            deadline=time.monotonic()+seconds
            while time.monotonic()<deadline:
                query()
                if test():return
                time.sleep(.2)
            raise RuntimeError("Card pool expectation failed: "+str((a.probes,b.probes,a.data,b.data)))
        ready=False
        try:
            while True:
                line=q.get(timeout=55)
                if line is None:raise RuntimeError("Supervisor exited: "+str(lines))
                if line=="READY":ready=True;break
            if mode=="--rotation":
                until(lambda:a.data>0 and b.data>0,13)
                wait_receipt(lambda rows:{r["preferred"] for r in rows if r["preferred"] is not None}=={0,1} and all(not r["ratings"] for r in rows))
                print("PASS timed card selects both real owned exits through Wintun and reports preferred ordinals",flush=True)
            else:
                until(lambda:b.data>0 and a.probes>0 and b.probes>0,11)
                assert a.data==0,("Faster verified preferred exit expected",a.data,b.data)
                wait_receipt(lambda rows:any(r["preferred"]==1 and all(x["checks"]>0 for x in r["ratings"]) for r in rows))
                b.online=False
                until(lambda:a.data>0,9)
                wait_receipt(lambda rows:any(r["preferred"]==0 and r["ratings"][0]["eligible"] and not r["ratings"][1]["eligible"] for r in rows))
                print("PASS rated card initially faster exit then real failover and measured telemetry",flush=True)
            count=a.data+b.data
            assert query(denied)!=0 and a.data+b.data==count,"Unselected process reached selected card"
            assert query(allowed,True)!=0 and a.data+b.data==count,"UDP reached TCP-only card"
            a.online=b.online=False
            time.sleep(2)
            assert query()!=0 and a.data+b.data==count,"All-down card delivered payload"
            if mode=="--score":wait_receipt(lambda rows:any(r["preferred"] is None and all(not x["eligible"] and x["checks"]>0 for x in r["ratings"]) for r in rows))
        except BaseException:
            if log.exists():print(log.read_text(errors="replace")[-4500:])
            raise
        finally:
            if proc.poll() is None:
                try:proc.stdin.write("STOP\n");proc.stdin.flush()
                except OSError:pass
                try:proc.wait(55)
                except subprocess.TimeoutExpired:proc.kill();proc.wait()
            reader.join(timeout=10)
            a.shutdown();b.shutdown()
            if reader.is_alive():raise RuntimeError("Supervisor reader did not stop")
            proc.stdin.close();proc.stdout.close()
            print("\n".join(lines),flush=True)
        assert ready and proc.returncode==0 and "STOPPED" in lines,"Native full-tunnel rollback not confirmed"
        print("PASS "+mode+" owned TCP card, unselected/UDP/all-down denied, baseline restored",flush=True)

exercise("--rotation");exercise("--score")
