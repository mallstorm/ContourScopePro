"""Disposable Windows CI adapter test: isolated IPv4 /32 & IPv6 /128, TCP+UDP; never a default route."""
import ctypes,http.server,ipaddress,json,os,pathlib,queue,shutil,signal,socketserver,subprocess,sys,tempfile,threading,time,uuid

if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true":
    print("TUN live fixture requires disposable Windows CI; local interfaces untouched")
    sys.exit(77)
if not ctypes.windll.shell32.IsUserAnAdmin():
    print("TUN live fixture requires elevated CI runner; no changes performed")
    sys.exit(77)
xray=pathlib.Path(sys.argv[1]).resolve();client=pathlib.Path(sys.argv[2]).resolve()
supervisor=pathlib.Path(sys.argv[3]).resolve() if len(sys.argv)>3 else None
name="ContourLab-"+uuid.uuid4().hex[:12]
guid=str(uuid.uuid4())
# TEST-NET benchmarking addresses; only this single host route will enter the new TUN.
host="198.18.15.2";prefix=host+"/32";gateway="198.18.15.1/30"
# Get-NetRoute serializes IPv6 in compressed canonical form; a random leading
# zero in the hextet must not make an existing route appear absent.
v6base="fd89:434f:4e54:"+format(int(uuid.uuid4().hex[:4],16) or 1,"x")+"::"
host6=str(ipaddress.IPv6Address(v6base+"2"));prefix6=host6+"/128";gateway6=str(ipaddress.IPv6Address(v6base+"1"))+"/126"
def ps(code):
    return subprocess.check_output(["powershell.exe","-NoLogo","-NoProfile","-NonInteractive","-Command",code],text=True,timeout=20).strip()
def routes():
    return ps("Get-NetRoute | Where-Object {$_.DestinationPrefix -in @('0.0.0.0/0','::/0')} | Sort-Object InterfaceIndex,DestinationPrefix,NextHop,RouteMetric | Select-Object InterfaceIndex,DestinationPrefix,NextHop,RouteMetric | ConvertTo-Json -Compress")
def fixture_routes():
    return ps(f"@(Get-NetRoute -ErrorAction SilentlyContinue | Where-Object {{$_.DestinationPrefix -in @(\'{prefix}\',\'{prefix6}\')}}).Count")
def adapters():
    return ps(f"@(Get-NetAdapter -Name '{name}' -IncludeHidden -ErrorAction SilentlyContinue).Count")
if fixture_routes()!="0" or adapters()!="0":
    raise RuntimeError("Fixture address or interface already exists; no modifications made")
baseline=routes()
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.count+=1;body=b"contour-tun-owned-fixture"
        self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body)
    def log_message(self,*args):pass
server=http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler);server.count=0
thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
class UdpHandler(socketserver.BaseRequestHandler):
    def handle(self):
        payload,sock=self.request
        if payload==b"contour-udp-request":
            self.server.count+=1;sock.sendto(b"contour-udp-reply",self.client_address)
udpserver=socketserver.ThreadingUDPServer(("127.0.0.1",0),UdpHandler);udpserver.count=0
threading.Thread(target=udpserver.serve_forever,daemon=True).start()
p=None;failure=None
with tempfile.TemporaryDirectory(prefix="contour-tun-lab-") as temp:
    work=pathlib.Path(temp);denied=work/"DeniedClient.exe";shutil.copy2(client,denied)
    cfg={
      "log":{"loglevel":"warning"},
      "inbounds":[{"tag":"lab","protocol":"tun","settings":{"name":name,"guid":guid,"desc":"Contour CI lab only","mtu":1500,"gateway":[gateway,gateway6],"autoSystemRoutingTable":[prefix,prefix6],"autoOutboundsInterface":""}}],
      "outbounds":[{"tag":"deny","protocol":"blackhole"},{"tag":"fixture","protocol":"freedom","settings":{"redirect":f"127.0.0.1:{server.server_port}"}},{"tag":"udp-fixture","protocol":"freedom","settings":{"redirect":f"127.0.0.1:{udpserver.server_address[1]}"}}],
      "routing":{"domainStrategy":"AsIs","rules":[{"type":"field","inboundTag":["lab"],"network":"udp","process":[client.as_posix()],"outboundTag":"udp-fixture"},{"type":"field","inboundTag":["lab"],"network":"tcp","process":[client.as_posix()],"outboundTag":"fixture"},{"type":"field","inboundTag":["lab"],"outboundTag":"deny"}]}
    }
    cfgpath=work/"lab.json";cfgpath.write_text(json.dumps(cfg),encoding="utf-8")
    logpath=work/"core.log"
    try:
        with logpath.open("wb") as log:
            if supervisor:
                p=subprocess.Popen([str(supervisor),str(xray),name,guid,gateway6,host6,client.as_posix(),str(server.server_port),str(udpserver.server_address[1])],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=log)
                messages=queue.Queue()
                def read_supervisor():
                    for line in p.stdout:
                        messages.put(line.decode("ascii","replace").strip())
                    messages.put("EOF")
                threading.Thread(target=read_supervisor,daemon=True).start()
                observed=messages.get(timeout=45)
                if observed!="READY":raise RuntimeError("Native TUN supervisor did not confirm readiness: "+observed)
            else:
                p=subprocess.Popen([str(xray),"run","-config",str(cfgpath)],stdout=log,stderr=log,creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
        ready=False
        for _ in range(40):
            if p.poll() is not None:break
            if fixture_routes()=="2" and adapters()=="1":
                ready=True;break
            time.sleep(.25)
        if not ready:
            print(f"Expected routes: {prefix}, {prefix6}; alias {name}",flush=True)
            print(ps(f"Get-NetRoute -InterfaceAlias '{name}' -ErrorAction SilentlyContinue | Select-Object DestinationPrefix,InterfaceIndex,NextHop,RouteMetric | ConvertTo-Json -Compress"),flush=True)
            print(ps(f"Get-NetAdapter -Name '{name}' -IncludeHidden -ErrorAction SilentlyContinue | Select-Object Name,InterfaceGuid,Status | ConvertTo-Json -Compress"),flush=True)
            raise RuntimeError("TUN adapter/host route not observed: "+logpath.read_text(errors="replace")[-1500:])
        assert routes()==baseline,"unexpected change to default routes"
        ok=subprocess.run([str(client),host,str(server.server_port)],timeout=12)
        if ok.returncode!=0 or server.count!=1:raise RuntimeError(f"Selected exact executable did not transfer via TUN (code={ok.returncode}, requests={server.count})")
        before=server.count
        bad=subprocess.run([str(denied),host,str(server.server_port)],timeout=12)
        if bad.returncode!=1 or server.count!=before:raise RuntimeError("Unexpected route for unselected executable")
        print("PASS IPv4 TCP exact process path and denied other executable",flush=True)
        for family,target,protocol,port,fixture in [
            ("IPv6",host6,"tcp",server.server_port,server),
            ("IPv4",host,"udp",udpserver.server_address[1],udpserver),
            ("IPv6",host6,"udp",udpserver.server_address[1],udpserver)]:
            args=[target,str(port)]+(["udp"] if protocol=="udp" else [])
            before=fixture.count
            good=subprocess.run([str(client),*args],timeout=12)
            if good.returncode!=0 or fixture.count!=before+1:raise RuntimeError(f"{family} {protocol}: requested process not transferred (code={good.returncode}, requests={fixture.count-before})")
            before=fixture.count
            bad=subprocess.run([str(denied),*args],timeout=12)
            if bad.returncode!=1 or fixture.count!=before:raise RuntimeError(f"{family} {protocol}: unexpected route for denied executable")
            print(f"PASS {family} {protocol} exact process path and blocked other executable",flush=True)
    except BaseException as exc:
        failure=exc
        print(logpath.read_text(errors="replace")[-3000:] if logpath.exists() else "No core log",flush=True)
    finally:
        if p and p.poll() is None:
            try:
                if supervisor:
                    p.stdin.write(b"STOP\n");p.stdin.flush()
                    p.wait(timeout=20)
                    if p.returncode!=0 or messages.get(timeout=2)!="STOPPED":
                        if failure is None:failure=RuntimeError("Native supervisor did not confirm graceful baseline restoration")
                else:
                    p.send_signal(signal.CTRL_BREAK_EVENT);p.wait(timeout=10)
            except (OSError,subprocess.TimeoutExpired,queue.Empty):
                p.terminate();p.wait(timeout=5)
                if failure is None:failure=RuntimeError("Graceful tunnel stop did not complete")
        # Assert cleanup from the backend, do not hide a failure by erasing evidence first.
        residual=fixture_routes()!="0" or adapters()!="0"
        if residual:
            if failure is None:failure=RuntimeError("Backend left its fixture route or adapter after stop")
            # Cleanup only the unique lab-owned name on an ephemeral runner.
            for owned in [prefix,prefix6]:ps(f"Get-NetRoute -InterfaceAlias '{name}' -DestinationPrefix '{owned}' -ErrorAction SilentlyContinue | Remove-NetRoute -Confirm:$false -ErrorAction SilentlyContinue")
        if routes()!=baseline and failure is None:failure=RuntimeError("Default routing baseline changed")
        server.shutdown();server.server_close();udpserver.shutdown();udpserver.server_close()
    if failure:raise failure
print("PASS real adapter, isolated IPv4/IPv6 routes, graceful cleanup and unchanged default routes"+(" via native supervisor" if supervisor else ""))
