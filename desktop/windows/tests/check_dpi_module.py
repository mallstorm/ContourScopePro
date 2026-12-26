"""Native byedpi module fixture, owned TCP endpoint only; no driver, service or external traffic."""
import pathlib,sys,socket,subprocess,tempfile,time,http.server,threading
exe=pathlib.Path(sys.argv[1]).resolve()
class Server(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.count+=1
        body=b"contour-dpi-local-fixture"
        self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body)
    def log_message(self,*args):pass
server=http.server.ThreadingHTTPServer(("127.0.0.1",0),Server);server.count=0
threading.Thread(target=server.serve_forever,daemon=True).start()
with socket.socket() as temporary:
    temporary.bind(("127.0.0.1",0));port=temporary.getsockname()[1]
def read(s,n):
    b=b""
    while len(b)<n:
        add=s.recv(n-len(b))
        if not add:raise RuntimeError("SOCKS reply ended")
        b+=add
    return b
with tempfile.TemporaryDirectory(prefix="contour-dpi-fixture-") as folder:
    logfile=pathlib.Path(folder)/"dpi.log"
    p=None
    try:
        with logfile.open("wb") as log:
            # Native core with explicitly chosen, harmless local fixture strategy.
            p=subprocess.Popen([str(exe),"--ip","127.0.0.1","--port",str(port),"--split","1"],cwd=folder,stdout=log,stderr=log)
        for _ in range(60):
            if p.poll() is not None:raise RuntimeError("DPI exited")
            try:
                with socket.create_connection(("127.0.0.1",port),.2) as s:
                    s.settimeout(2);s.sendall(b"\x05\x01\x00")
                    if read(s,2)==b"\x05\x00":break
            except OSError:time.sleep(.1)
        else:raise RuntimeError("DPI SOCKS5 listener failed")
        owner=subprocess.check_output(["powershell.exe","-NoLogo","-NoProfile","-NonInteractive","-Command",f"@(Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort {port} -State Listen -ErrorAction SilentlyContinue).OwningProcess"],text=True,timeout=10)
        assert [int(x) for x in owner.split()]==[p.pid],owner
        with socket.create_connection(("127.0.0.1",port),2) as s:
            s.settimeout(5);s.sendall(b"\x05\x01\x00")
            assert read(s,2)==b"\x05\x00"
            s.sendall(b"\x05\x01\x00\x01\x7f\x00\x00\x01"+server.server_port.to_bytes(2,"big"))
            r=read(s,4);assert r[1]==0,r
            n={1:6,4:18}.get(r[3]);read(s,n if n else read(s,1)[0]+2)
            s.sendall(b"GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
            response=b""
            while b"contour-dpi-local-fixture" not in response:
                add=s.recv(4096)
                if not add:break
                response+=add
            assert b"contour-dpi-local-fixture" in response and b"200 OK" in response,response
        assert server.count==1
        print("PASS real ByeDPI SOCKS5 and owned HTTP request, not public bypass claim")
    except:
        print(logfile.read_text(errors="replace")[-2000:] if logfile.exists() else "")
        raise
    finally:
        if p and p.poll() is None:
            p.terminate()
            try:p.wait(timeout=3)
            except subprocess.TimeoutExpired:p.kill();p.wait(timeout=3)
        server.shutdown();server.server_close()
    with socket.socket() as checker:
        checker.settimeout(.5)
        if checker.connect_ex(("127.0.0.1",port))==0:raise RuntimeError("DPI listener remains after stop")
print("PASS listener removed after stop")
