"""Independent owned HTTP(S) UPnP description/SOAP fixture and local SSDP response."""
import ctypes,hashlib,http.server,html,os,pathlib,shutil,socket,ssl,subprocess,sys,tempfile,threading
import xml.etree.ElementTree as ET
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if p.is_file():openssl=str(p)
if not openssl:raise RuntimeError("OpenSSL not available")
SERVICE="urn:schemas-upnp-org:service:ContentDirectory:2"
SOAP="http://schemas.xmlsoap.org/soap/envelope/"
def description(control="/ctl"):
    return f'<root xmlns="urn:schemas-upnp-org:device-1-0"><device><friendlyName>Owned Media</friendlyName><manufacturer>Fixture</manufacturer><modelName>Model A</modelName><serviceList><service><serviceType>{SERVICE}</serviceType><controlURL>{control}</controlURL></service></serviceList></device></root>'
def page(rows,num,total):
    didl='<DIDL-Lite xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/" xmlns:dc="http://purl.org/dc/elements/1.1/">'+rows+'</DIDL-Lite>'
    return f'<s:Envelope xmlns:s="{SOAP}"><s:Body><u:BrowseResponse xmlns:u="{SERVICE}"><Result>{html.escape(didl)}</Result><NumberReturned>{num}</NumberReturned><TotalMatches>{total}</TotalMatches><UpdateID>1</UpdateID></u:BrowseResponse></s:Body></s:Envelope>'
class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def reply(self,text,status=200,headers={}):
        body=text.encode();self.send_response(status);self.send_header("Content-Type","text/xml; charset=utf-8");self.send_header("Content-Length",str(len(body)))
        for k,v in headers.items():self.send_header(k,v)
        self.end_headers();self.wfile.write(body)
    def do_GET(self):
        self.server.events.append(("GET",self.path))
        if self.path=="/desc.xml":self.reply(description())
        elif self.path=="/redirect":self.reply("",302,{"Location":"/desc.xml"})
        elif self.path=="/dtd":self.reply('<!DOCTYPE root [<!ENTITY a "bad">]>'+description().replace("Owned Media","&a;"))
        elif self.path=="/foreign":self.reply(description("http://127.0.0.2/ctl"))
        else:self.reply("",404)
    def do_POST(self):
        self.server.events.append(("POST",self.path));assert self.path=="/ctl" and self.headers["SOAPACTION"]=='"'+SERVICE+'#Browse"'
        assert not self.headers.get("Authorization")
        body=self.rfile.read(int(self.headers["Content-Length"]));root=ET.fromstring(body);browse=root.find(f"{{{SOAP}}}Body/{{{SERVICE}}}Browse")
        assert browse is not None and browse.findtext("BrowseFlag")=="BrowseDirectChildren" and browse.findtext("RequestedCount")=="50"
        id=browse.findtext("ObjectID");start=int(browse.findtext("StartingIndex"))
        self.server.browses.append((id,start))
        if id=="0" and start==0:
            self.reply(page('<container id="folder"><dc:title>My &amp; folder</dc:title></container><item id="video"><dc:title>Video</dc:title><res protocolInfo="http-get:*:video/mp4:*">'+self.server.origin+'/media.mp4</res></item>',2,3))
        elif id=="0" and start==2:self.reply(page('<item id="foreign"><dc:title>Foreign</dc:title><res protocolInfo="http-get:*:video/mp4:*">http://127.0.0.2/media.mp4</res></item>',1,3))
        elif id=="folder":self.reply(page("",0,0))
        elif id=="bad-count":self.reply(page("",1,1))
        else:self.reply("",400)
class Server(http.server.ThreadingHTTPServer):daemon_threads=False
with tempfile.TemporaryDirectory(prefix="contour-owned-dlna-") as tmp:
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI DLNA fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
    try:
        for secure in (False,True):
            with Server(("127.0.0.1",0),Handler) as server:
                server.origin=("https" if secure else "http")+f"://127.0.0.1:{server.server_port}";server.events=[];server.browses=[]
                if secure:server.socket=tls.wrap_socket(server.socket,server_side=True)
                udp=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);udp.bind(("127.0.0.1",0));udp.settimeout(15);udp_seen=[];udp_errors=[]
                def responder():
                    try:
                        request,peer=udp.recvfrom(8192);assert request.startswith(b"M-SEARCH * HTTP/1.1\r\n") and b"ContentDirectory:1" in request;udp_seen.append(True)
                        def send(url):
                            udp.sendto(f"HTTP/1.1 200 OK\r\nLOCATION: {url}\r\nST: urn:schemas-upnp-org:service:ContentDirectory:1\r\nUSN: uuid:owned\r\nSERVER: fixture\r\n\r\n".encode(),peer)
                        send(server.origin+"/desc.xml");send(server.origin+"/desc.xml");send("http://127.0.0.2/desc.xml")
                    except Exception as e:udp_errors.append(repr(e))
                u=threading.Thread(target=responder);listener=threading.Thread(target=server.serve_forever);listener.start()
                if not secure:u.start()
                try:
                    args=[str(test),server.origin,str(udp.getsockname()[1]),"tls" if secure else "plain"]
                    if secure:
                        subprocess.run(args+["reject"],check=True,timeout=20);assert not server.events,"untrusted TLS request reached HTTP"
                        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
                    subprocess.run(args+["full"],check=True,timeout=40)
                    if not secure:u.join();assert udp_seen and not udp_errors,udp_errors
                    assert server.browses==[("0",0),("0",2),("folder",0),("bad-count",0)],server.browses
                    assert server.events==[("GET","/desc.xml"),("POST","/ctl"),("POST","/ctl"),("POST","/ctl"),("GET","/redirect"),("GET","/dtd"),("GET","/foreign"),("POST","/ctl")],server.events
                finally:
                    udp.close();server.shutdown();listener.join()
                    if u.is_alive():u.join(timeout=16)
        print("PASS independent DLNA HTTP/TLS Browse and owned SSDP loopback")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
