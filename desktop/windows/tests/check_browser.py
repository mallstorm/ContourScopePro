"""Native browser rendering and proxy verification. All content and TCP endpoints owned locally."""
import http.server,pathlib,queue,socket,socketserver,subprocess,sys,threading,urllib.parse,time
sys.stdout.reconfigure(encoding="utf-8",errors="backslashreplace")
sys.stderr.reconfigure(encoding="utf-8",errors="backslashreplace")
exe=pathlib.Path(sys.argv[1]).resolve()
class Web(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.count+=1
        path=urllib.parse.urlsplit(self.path).path;self.server.paths.append(path)
        body=b"<html><title>Contour fixture web</title><body>Owned web</body></html>"
        if path=="/slow-page":time.sleep(3)
        if path=="/spa-entry":body=b"<html><title>Contour fixture web</title><body><button style='position:fixed;inset:0;width:100%;height:100%' id='own'>Owned SPA: click</button><script>document.getElementById('own').addEventListener('click',function(e){if(!e.isTrusted||!navigator.userActivation.isActive){document.title='Untrusted SPA activation';return;}history.pushState({},'', '/spa-current?fixture_token=never_persist#private-fragment');document.title='Contour fixture SPA activated';},{once:true});</script></body></html>"
        content_type="text/html"
        if path=="/data-seed":
            body=b"<html><title>Waiting</title><script>localStorage.setItem('contour_fixture','1');document.title=document.cookie.includes('contour_fixture=1')&&localStorage.getItem('contour_fixture')==='1'?'Contour data seeded':'Seed failed';</script></html>"
        if path=="/data-check":
            cookie="contour_fixture=1" in self.headers.get("Cookie","")
            self.server.cookies.append(cookie)
            body=b"<html><title>Waiting</title><script>const c=document.cookie.includes('contour_fixture=1'),s=localStorage.getItem('contour_fixture')==='1';document.title=c&&s?'Contour data exists':!c&&!s?'Contour data absent':'Partial data';</script></html>"
        if path in ("/cache-one","/cache-two","/cache-three"):
            body=b"<html><title>Waiting</title><script src='/owned-cache'></script><script>document.title=window.fixtureCache?'Contour cache ready':'Cache resource failed';</script></html>"
        if path=="/owned-cache":body=b"window.fixtureCache=true;";content_type="application/javascript"
        try:
            self.send_response(200);self.send_header("Content-Type",content_type);self.send_header("Content-Length",str(len(body)))
            self.send_header("Cache-Control","public,max-age=3600" if path=="/owned-cache" else "no-store")
            if path=="/data-seed":self.send_header("Set-Cookie","contour_fixture=1; Path=/; SameSite=Lax")
            self.end_headers();self.wfile.write(body)
        except (BrokenPipeError,ConnectionResetError):pass
    def log_message(self,*args):pass
class Socks(socketserver.BaseRequestHandler):
    def read(self,n):
        data=b""
        while len(data)<n:
            b=self.request.recv(n-len(data))
            if not b:raise OSError("SOCKS closed")
            data+=b
        return data
    def handle(self):
        self.request.settimeout(5)
        try:
            version,length=self.read(2);methods=self.read(length)
            if version!=5 or 0 not in methods:return
            self.request.sendall(b"\x05\x00")
            v,cmd,r,kind=self.read(4)
            if (v,cmd,r,kind)!=(5,1,0,3):return
            domain=self.read(self.read(1)[0]).decode("ascii");port=int.from_bytes(self.read(2),"big")
            self.server.attempts.append((domain,port))
            if domain not in ("xcoesgyw3ulahljraxbdfg3lloesn3lcbuyw3awzosyka6ujtgcvymqd.onion","contour-fixture.i2p") or port!=80:
                self.request.sendall(b"\x05\x02\x00\x01\x00\x00\x00\x00\x00\x00");return
            self.request.sendall(b"\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00")
            req=b""
            while b"\r\n\r\n" not in req and len(req)<8192:
                b=self.request.recv(2048)
                if not b:return
                req+=b
            if b"GET " not in req:return
            self.server.domains.append(domain)
            title="Contour fixture tor" if domain.endswith(".onion") else "Contour fixture i2p"
            body=f"<html><title>{title}</title><body>Owned private fixture</body></html>".encode()
            self.request.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: "+str(len(body)).encode()+b"\r\nConnection: close\r\n\r\n"+body)
        except OSError:pass
web=http.server.ThreadingHTTPServer(("127.0.0.1",0),Web);web.count=0;web.paths=[];web.cookies=[]
socks=socketserver.ThreadingTCPServer(("127.0.0.1",0),Socks);socks.daemon_threads=True;socks.domains=[];socks.attempts=[]
threading.Thread(target=web.serve_forever,daemon=True).start()
threading.Thread(target=socks.serve_forever,daemon=True).start()
p=subprocess.Popen([str(exe),str(web.server_port),str(socks.server_address[1])],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding="utf-8",errors="replace")
messages=queue.Queue()
def read():
    for line in p.stdout:messages.put(line.rstrip())
    messages.put("EOF")
threading.Thread(target=read,daemon=True).start()
stopped=False
try:
    while True:
        line=messages.get(timeout=75);print(line,flush=True)
        if line=="STOP-SOCKS":
            assert {"/private-path","/second-page","/spa-entry","/slow-page"}.issubset(set(web.paths)) and "/spa-current" not in web.paths and web.paths.count("/spa-entry")==1,web.paths
            assert web.cookies==[True,True,False] and web.paths.count("/owned-cache")==2 and "/clear-blocked" not in web.paths,(web.cookies,web.paths)
            assert web.count>=1 and "xcoesgyw3ulahljraxbdfg3lloesn3lcbuyw3awzosyka6ujtgcvymqd.onion" in socks.domains and "contour-fixture.i2p" in socks.domains,(web.count,socks.domains)
            socks.shutdown();socks.server_close();stopped=True
            p.stdin.write("CONTINUE\n");p.stdin.flush()
        if line=="EOF":break
    p.wait(timeout=10)
    if p.returncode==77:sys.exit(77)
    assert p.returncode==0 and stopped,p.returncode
    print("PASS actual embedded WebView2 ordinary/direct and separate remote-DNS private modes, no fallback; no public traffic")
finally:
    if p.returncode not in (0,77):print("Owned SOCKS attempts:",socks.attempts,flush=True)
    if p.poll() is None:p.terminate();p.wait(timeout=5)
    if not stopped:socks.shutdown();socks.server_close()
    web.shutdown();web.server_close()
