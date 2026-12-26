"""Disposable CI-only full route and WFP/DNS restoration. No user-machine changes.
The default route is explicit direct through Xray, with owned local SOCKS/DoH fixtures.
A native local watchdog bounds full routing even if the runner loses its network.
"""
import ctypes,http.server,ipaddress,json,os,pathlib,queue,shutil,socket,socketserver,ssl,subprocess,sys,tempfile,threading,uuid
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Full tunnel fixture requires elevated disposable Windows CI");sys.exit(77)
core,client,host=(pathlib.Path(v).resolve() for v in sys.argv[1:4])
name="ContourLabFull-"+uuid.uuid4().hex[:12];guid=str(uuid.uuid4())
def ps(code):return subprocess.check_output(["powershell.exe","-NoLogo","-NoProfile","-NonInteractive","-Command",code],text=True,timeout=15).strip()
def baseline():
    return ps("$r=Get-NetRoute | Where-Object {$_.DestinationPrefix -in @('0.0.0.0/0','::/0')} | Sort-Object InterfaceIndex,DestinationPrefix,NextHop,RouteMetric | Select-Object InterfaceIndex,DestinationPrefix,NextHop,RouteMetric; $i=Get-NetIPInterface | Sort-Object InterfaceIndex,AddressFamily | Select-Object InterfaceIndex,AddressFamily,WeakHostSend,WeakHostReceive,InterfaceMetric; $d=Get-DnsClientServerAddress | Sort-Object InterfaceIndex,AddressFamily | Select-Object InterfaceIndex,AddressFamily,ServerAddresses; @{routes=@($r);interfaces=@($i);dns=@($d)} | ConvertTo-Json -Depth 6 -Compress")
def adapter_exists():return ps(f"@(Get-NetAdapter -Name '{name}' -IncludeHidden -ErrorAction SilentlyContinue).Count")!="0"
if adapter_exists():raise RuntimeError("Fixture alias exists; no changes made")
openssl=shutil.which("openssl")
if not openssl:
    candidate=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git/usr/bin/openssl.exe"
    if candidate.is_file():openssl=str(candidate)
if not openssl:raise RuntimeError("OpenSSL fixture tool required")
class SocksHandler(socketserver.BaseRequestHandler):
    def read(self,n):
        value=b""
        while len(value)<n:
            block=self.request.recv(n-len(value))
            if not block:raise OSError("SOCKS closed")
            value+=block
        return value
    def handle(self):
        self.request.settimeout(4)
        try:
            v,n=self.read(2);methods=self.read(n)
            if v!=5 or 0 not in methods:return
            self.request.sendall(b"\x05\x00")
            version,cmd,_,kind=self.read(4)
            if version!=5 or cmd!=1:return
            if kind==1:target=str(ipaddress.IPv4Address(self.read(4)))
            elif kind==4:target=str(ipaddress.IPv6Address(self.read(16)))
            elif kind==3:target=self.read(self.read(1)[0]).decode("ascii")
            else:return
            port=int.from_bytes(self.read(2),"big")
            # No upstream connection. Accept only our unique benchmark fixture request.
            if target!="198.18.77.2" or port!=18080:
                self.request.sendall(b"\x05\x02\x00\x01\x00\x00\x00\x00\x00\x00");return
            self.request.sendall(b"\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00")
            data=b""
            while b"\r\n\r\n" not in data and len(data)<8192:
                block=self.request.recv(2048)
                if not block:return
                data+=block
            if b"GET " not in data:return
            self.server.count+=1
            body=b"contour-tun-owned-fixture"
            self.request.sendall(b"HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body)
        except OSError:pass
class DohHandler(socketserver.BaseRequestHandler):
    # Xray's DoH transport is HTTP/2, not HTTP/1.1. Negotiate h2 and use a
    # genuine HTTP/2 implementation; no change to the production core or TLS.
    def answer(self,headers,q):
        import struct
        if headers.get(":method")!="POST" or headers.get(":path")!="/dns-query" or headers.get("content-type")!="application/dns-message" or not 17<=len(q)<=1024:return None
        cursor=12;labels=[]
        while cursor<len(q) and q[cursor]:
            m=q[cursor];cursor+=1
            if m>63 or cursor+m>len(q):return None
            labels.append(q[cursor:cursor+m].lower());cursor+=m
        if cursor+5>len(q) or not b".".join(labels).endswith(b"contour-full-fixture.test"):return None
        cursor+=1;kind=int.from_bytes(q[cursor:cursor+2],"big")
        if kind not in (1,28):return None
        answer=bytearray(q[:cursor+4]);answer[2:4]=b"\x81\x80";answer[6:8]=b"\x00\x01";answer[8:12]=b"\x00\x00\x00\x00"
        data=bytes([198,18,77,2]) if kind==1 else bytes.fromhex("fd89434f4e5400770000000000000002")
        answer.extend(b"\xc0\x0c"+struct.pack("!HHIH",kind,1,30,len(data))+data)
        self.server.count+=1
        return bytes(answer)
    def handle(self):
        from h2.connection import H2Connection
        from h2.config import H2Configuration
        from h2.events import RequestReceived,DataReceived,StreamEnded,ConnectionTerminated
        if self.request.selected_alpn_protocol()!="h2":return
        self.request.settimeout(15)
        conn=H2Connection(config=H2Configuration(client_side=False,header_encoding="utf-8"))
        conn.initiate_connection();self.request.sendall(conn.data_to_send())
        streams={}
        try:
            while True:
                data=self.request.recv(8192)
                if not data:return
                for event in conn.receive_data(data):
                    if isinstance(event,RequestReceived):streams[event.stream_id]=[dict(event.headers),bytearray()]
                    elif isinstance(event,DataReceived):
                        conn.acknowledge_received_data(event.flow_controlled_length,event.stream_id)
                        if event.stream_id in streams:
                            streams[event.stream_id][1].extend(event.data)
                            if len(streams[event.stream_id][1])>1024:conn.reset_stream(event.stream_id);streams.pop(event.stream_id,None)
                    elif isinstance(event,StreamEnded):
                        if event.stream_id not in streams:continue
                        headers,q=streams.pop(event.stream_id)
                        answer=self.answer(headers,q)
                        if answer is None:conn.send_headers(event.stream_id,[(":status","400")],end_stream=True)
                        else:
                            conn.send_headers(event.stream_id,[(":status","200"),("content-type","application/dns-message"),("content-length",str(len(answer)))])
                            conn.send_data(event.stream_id,answer,end_stream=True)
                    elif isinstance(event,ConnectionTerminated):return
                ready=conn.data_to_send()
                if ready:self.request.sendall(ready)
        except (OSError,ssl.SSLError):return
with tempfile.TemporaryDirectory(prefix="contour-full-ci-") as d:
    root=pathlib.Path(d);denied=root/"DeniedClient.exe";shutil.copy2(client,denied)
    cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer"
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI full DoH","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    import hashlib
    thumb=hashlib.sha1(der.read_bytes()).hexdigest()
    socks=socketserver.ThreadingTCPServer(("127.0.0.1",0),SocksHandler);socks.count=0
    doh=socketserver.ThreadingTCPServer(("127.0.0.1",0),DohHandler);doh.daemon_threads=True;doh.count=0
    tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key);tls.set_alpn_protocols(["h2"]);doh.socket=tls.wrap_socket(doh.socket,server_side=True)
    threading.Thread(target=socks.serve_forever,daemon=True).start();threading.Thread(target=doh.serve_forever,daemon=True).start()
    proc=None;failure=None;trusted=False;before=baseline();log=root/"host.log";corelog=root/"core.log"
    try:
        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
        with log.open("wb") as f:
            proc=subprocess.Popen([str(host),str(core),name,guid,client.as_posix(),denied.as_posix(),str(socks.server_address[1]),f"https://127.0.0.1:{doh.server_address[1]}/dns-query",str(corelog)],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=f)
        messages=queue.Queue()
        def read():
            for line in proc.stdout:messages.put(line.decode("ascii","replace").strip())
            messages.put("EOF")
        threading.Thread(target=read,daemon=True).start()
        assert messages.get(timeout=45)=="READY","Full tunnel native readiness failed"
        # No external destination is contacted: benchmarking IP is routed to our SOCKS responder.
        good=subprocess.run([str(client),"198.18.77.2","18080"],timeout=10)
        if good.returncode!=0 or socks.count!=1:raise RuntimeError("Selected application did not reach owned full-tunnel SOCKS fixture")
        bad=subprocess.run([str(denied),"198.18.77.2","18080"],timeout=10)
        if bad.returncode!=1 or socks.count!=1:raise RuntimeError("Denied application reached fixture")
        print("PASS full default route, exact EXE to loopback SOCKS, explicit denied copy",flush=True)
        # Real Windows DNS resolver through TUN. Domain is reserved .test and controlled locally.
        direct=ps("Resolve-DnsName -Name direct.contour-full-fixture.test -Server 198.18.0.2 -Type A -DnsOnly -NoHostsFile -ErrorAction Stop | Select-Object -ExpandProperty IPAddress")
        if "198.18.77.2" not in direct or doh.count<1:raise RuntimeError("Direct query to TUN DNS peer failed")
        answer=ps("Resolve-DnsName -Name system.contour-full-fixture.test -Type A -DnsOnly -NoHostsFile -ErrorAction Stop | Select-Object -ExpandProperty IPAddress")
        if "198.18.77.2" not in answer or doh.count<2:raise RuntimeError("Smart DNS through actual system resolver not confirmed")
        print("PASS real per-domain Smart DNS through full TUN",flush=True)
    except BaseException as exc:
        failure=exc
        print(f"DoH owned fixture requests: {doh.count}; SOCKS requests: {socks.count}",flush=True)
        if log.exists():print(log.read_text(errors="replace")[-3000:],flush=True)
        if corelog.exists():print(corelog.read_text(errors="replace")[-9000:],flush=True)
    finally:
        if proc and proc.poll() is None:
            try:
                proc.stdin.write(b"STOP\n");proc.stdin.flush();proc.wait(timeout=25)
                if proc.returncode!=0 or messages.get(timeout=2)!="STOPPED":
                    if failure is None:failure=RuntimeError("Full TUN rollback not acknowledged")
            except (OSError,subprocess.TimeoutExpired,queue.Empty):
                proc.terminate();proc.wait(timeout=5)
                if failure is None:failure=RuntimeError("Full TUN stop timeout")
        # Never hide residual adapter or route evidence; only disposable CI cleanup if needed.
        residual=adapter_exists()
        if residual or baseline()!=before:
            if failure is None:failure=RuntimeError("Full route / DNS / weak-host baseline not restored")
            if residual:
                # Only exact fixture-owned adapter; no user-machine or unrelated route modifications.
                ps(f"Get-NetRoute -InterfaceAlias '{name}' -ErrorAction SilentlyContinue | Remove-NetRoute -Confirm:$false -ErrorAction SilentlyContinue; Set-DnsClientServerAddress -InterfaceAlias '{name}' -ResetServerAddresses -ErrorAction SilentlyContinue; Disable-NetAdapter -Name '{name}' -Confirm:$false -ErrorAction SilentlyContinue")
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
        socks.shutdown();socks.server_close();doh.shutdown();doh.server_close()
    if failure:raise failure
print("PASS full TUN stop, original default routes, interface flags and DNS restored")
