"""Disposable Windows CI adapter test: one documentation /32 only; never a default route."""
import ctypes,http.server,json,os,pathlib,shutil,signal,subprocess,sys,tempfile,threading,time,uuid

if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true":
    print("TUN live fixture requires disposable Windows CI; local interfaces untouched")
    sys.exit(77)
if not ctypes.windll.shell32.IsUserAnAdmin():
    print("TUN live fixture requires elevated CI runner; no changes performed")
    sys.exit(77)
xray=pathlib.Path(sys.argv[1]).resolve();client=pathlib.Path(sys.argv[2]).resolve()
name="ContourLab-"+uuid.uuid4().hex[:12]
guid=str(uuid.uuid4())
# TEST-NET benchmarking addresses; only this single host route will enter the new TUN.
host="198.18.15.2";prefix=host+"/32";gateway="198.18.15.1/30"
def ps(code):
    return subprocess.check_output(["powershell.exe","-NoLogo","-NoProfile","-NonInteractive","-Command",code],text=True,timeout=20).strip()
def routes():
    return ps("Get-NetRoute | Where-Object {$_.DestinationPrefix -in @('0.0.0.0/0','::/0')} | Sort-Object InterfaceIndex,DestinationPrefix,NextHop,RouteMetric | Select-Object InterfaceIndex,DestinationPrefix,NextHop,RouteMetric | ConvertTo-Json -Compress")
def fixture_routes():
    return ps(f"@(Get-NetRoute -DestinationPrefix '{prefix}' -ErrorAction SilentlyContinue).Count")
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
p=None;failure=None
with tempfile.TemporaryDirectory(prefix="contour-tun-lab-") as temp:
    work=pathlib.Path(temp);denied=work/"DeniedClient.exe";shutil.copy2(client,denied)
    cfg={
      "log":{"loglevel":"warning"},
      "inbounds":[{"tag":"lab","protocol":"tun","settings":{"name":name,"guid":guid,"desc":"Contour CI lab only","mtu":1500,"gateway":[gateway],"autoSystemRoutingTable":[prefix],"autoOutboundsInterface":""}}],
      "outbounds":[{"tag":"deny","protocol":"blackhole"},{"tag":"fixture","protocol":"freedom","settings":{"redirect":f"127.0.0.1:{server.server_port}"}}],
      "routing":{"domainStrategy":"AsIs","rules":[{"type":"field","inboundTag":["lab"],"process":[client.as_posix()],"outboundTag":"fixture"},{"type":"field","inboundTag":["lab"],"outboundTag":"deny"}]}
    }
    cfgpath=work/"lab.json";cfgpath.write_text(json.dumps(cfg),encoding="utf-8")
    logpath=work/"core.log"
    try:
        with logpath.open("wb") as log:
            p=subprocess.Popen([str(xray),"run","-config",str(cfgpath)],stdout=log,stderr=log,creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
        ready=False
        for _ in range(40):
            if p.poll() is not None:break
            if fixture_routes()=="1" and adapters()=="1":
                ready=True;break
            time.sleep(.25)
        if not ready:raise RuntimeError("TUN adapter/host route not observed: "+logpath.read_text(errors="replace")[-1500:])
        assert routes()==baseline,"unexpected change to default routes"
        ok=subprocess.run([str(client),host,str(server.server_port)],timeout=12)
        if ok.returncode!=0 or server.count!=1:raise RuntimeError(f"Selected exact executable did not transfer via TUN (code={ok.returncode}, requests={server.count})")
        before=server.count
        bad=subprocess.run([str(denied),host,str(server.server_port)],timeout=12)
        if bad.returncode!=1 or server.count!=before:raise RuntimeError("Unexpected route for unselected executable")
        print("PASS exact process path route and denied other executable via real Wintun",flush=True)
    except BaseException as exc:
        failure=exc
        print(logpath.read_text(errors="replace")[-3000:] if logpath.exists() else "No core log",flush=True)
    finally:
        if p and p.poll() is None:
            try:p.send_signal(signal.CTRL_BREAK_EVENT);p.wait(timeout=10)
            except (OSError,subprocess.TimeoutExpired):
                p.terminate();p.wait(timeout=5)
                if failure is None:failure=RuntimeError("Graceful tunnel stop did not complete")
        # Assert cleanup from the backend, do not hide a failure by erasing evidence first.
        residual=fixture_routes()!="0" or adapters()!="0"
        if residual:
            if failure is None:failure=RuntimeError("Backend left its fixture route or adapter after stop")
            # Cleanup only the unique lab-owned name on an ephemeral runner.
            ps(f"Get-NetRoute -InterfaceAlias '{name}' -DestinationPrefix '{prefix}' -ErrorAction SilentlyContinue | Remove-NetRoute -Confirm:$false -ErrorAction SilentlyContinue")
        if routes()!=baseline and failure is None:failure=RuntimeError("Default routing baseline changed")
        server.shutdown();server.server_close()
    if failure:raise failure
print("PASS real adapter, one host route, graceful cleanup and unchanged default routes")
