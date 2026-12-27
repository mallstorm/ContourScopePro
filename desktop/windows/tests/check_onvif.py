"""Independent owned ONVIF HTTP/TLS camera fixture. No camera or RTSP media contacted."""
import base64,ctypes,datetime,hashlib,http.server,os,pathlib,re,shutil,ssl,subprocess,sys,tempfile,threading
import xml.etree.ElementTree as ET
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if p.is_file():openssl=str(p)
if not openssl:raise RuntimeError("OpenSSL not available")
D="http://www.onvif.org/ver10/device/wsdl";M1="http://www.onvif.org/ver10/media/wsdl";M2="http://www.onvif.org/ver20/media/wsdl";TT="http://www.onvif.org/ver10/schema"
S="http://www.w3.org/2003/05/soap-envelope";W="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd";U="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd"
USER="fixture-user";PASS="fixture-pass";REALM="camera-fixture";NONCE="owned-http-digest-nonce"
def tag(ns,name):return f"{{{ns}}}{name}"
def envelope(content):return f'<s:Envelope xmlns:s="{S}" xmlns:d="{D}" xmlns:m1="{M1}" xmlns:m2="{M2}" xmlns:t="{TT}"><s:Body>{content}</s:Body></s:Envelope>'
def check_digest(header,path,algorithm):
    if not header.startswith("Digest "):return False
    pairs=dict((m.group(1),m.group(2) if m.group(2) is not None else m.group(3)) for m in re.finditer(r'([a-zA-Z0-9_-]+)=(?:"([^"]*)"|([^,\s]+))',header[7:]))
    if pairs.get("username")!=USER or pairs.get("realm")!=REALM or pairs.get("nonce")!=NONCE or pairs.get("uri")!=path or pairs.get("algorithm")!=algorithm or pairs.get("qop")!="auth" or pairs.get("nc")!="00000001":return False
    c=pairs.get("cnonce","");assert len(c)==32
    h=lambda text:hashlib.new("sha256" if algorithm=="SHA-256" else "md5",text.encode()).hexdigest()
    a1=h(f"{USER}:{REALM}:{PASS}")
    if algorithm.endswith("-sess"):a1=h(f"{a1}:{NONCE}:{c}")
    a2=h("POST:"+path);want=h(f"{a1}:{NONCE}:00000001:{c}:auth:{a2}")
    return pairs.get("response")==want
class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def reply(self,body="",status=200,headers={}):
        b=body.encode();self.send_response(status);self.send_header("Content-Type","application/soap+xml");self.send_header("Content-Length",str(len(b)))
        for k,v in headers.items():self.send_header(k,v)
        self.end_headers();self.wfile.write(b)
    def do_POST(self):
        try:
            body=self.rfile.read(int(self.headers["Content-Length"]));root=ET.fromstring(body);node=root.find(tag(S,"Body"))[0];ns,action=node.tag[1:].split("}",1)
            assert self.headers["Content-Type"]==f'application/soap+xml; charset=utf-8; action="{ns}/{action}"'
            token=root.find(tag(S,"Header")+"/"+tag(W,"Security")+"/"+tag(W,"UsernameToken"));assert token is not None and token.findtext(tag(W,"Username"))==USER
            n=base64.b64decode(token.findtext(tag(W,"Nonce")));created=token.findtext(tag(U,"Created"));assert len(n)==16 and n not in self.server.nonces;self.server.nonces.add(n)
            assert abs((datetime.datetime.now(datetime.timezone.utc)-datetime.datetime.fromisoformat(created.replace("Z","+00:00"))).total_seconds())<180
            p=token.findtext(tag(W,"Password"));expected=base64.b64encode(hashlib.sha1(n+created.encode()+PASS.encode()).digest()).decode()
            self.server.requests.append((self.path,action))
            algorithm="MD5-sess" if self.server.v2 else "SHA-256"
            auth=self.headers.get("Authorization","")
            if p!=expected or not check_digest(auth,self.path,algorithm):
                if auth:self.server.rejected+=1
                self.reply("",401,{"WWW-Authenticate":f'Digest realm="{REALM}", nonce="{NONCE}", algorithm={algorithm}, qop="auth"'});return
            self.server.authorized.append((self.path,action))
            prefix="m2" if self.server.v2 else "m1"
            if action=="GetDeviceInformation":
                assert ns==D
                if self.server.v2:self.reply(envelope('<s:Fault xmlns:ter="http://www.onvif.org/ver10/error"><s:Code><s:Value>s:Sender</s:Value><s:Subcode><s:Value>ter:ActionNotSupported</s:Value></s:Subcode></s:Code><s:Reason><s:Text xml:lang="en">Unsupported</s:Text></s:Reason></s:Fault>'),500)
                else:self.reply(envelope('<d:GetDeviceInformationResponse><d:Manufacturer>Owned Camera</d:Manufacturer><d:Model>CI</d:Model><d:FirmwareVersion>1</d:FirmwareVersion></d:GetDeviceInformationResponse>'))
            elif action=="GetCapabilities":
                assert ns==D and node.findtext(tag(D,"Category"))=="All"
                if self.path=="/foreign":self.reply(envelope('<d:GetCapabilitiesResponse><d:Capabilities><t:Media XAddr="http://127.0.0.2/media"/></d:Capabilities></d:GetCapabilitiesResponse>'))
                elif self.server.v2:self.reply(envelope('<d:GetCapabilitiesResponse><d:Capabilities/></d:GetCapabilitiesResponse>'))
                else:self.reply(envelope(f'<d:GetCapabilitiesResponse><d:Capabilities><t:Media XAddr="{self.server.origin}/media"/></d:Capabilities></d:GetCapabilitiesResponse>'))
            elif action=="GetServices":
                assert self.server.v2 and ns==D and node.findtext(tag(D,"IncludeCapability"))=="false"
                self.reply(envelope(f'<d:GetServicesResponse><d:Service><d:Namespace>{M2}</d:Namespace><d:XAddr>{self.server.origin}/media</d:XAddr></d:Service></d:GetServicesResponse>'))
            elif action=="GetProfiles":
                assert self.path=="/media" and ns==(M2 if self.server.v2 else M1)
                self.reply(envelope(f'<{prefix}:GetProfilesResponse><{prefix}:Profiles token="p1"><t:Name>Main</t:Name></{prefix}:Profiles><{prefix}:Profiles token="p2"><{prefix}:Name>Sub</{prefix}:Name></{prefix}:Profiles></{prefix}:GetProfilesResponse>'))
            elif action=="GetStreamUri":
                assert self.path=="/media" and node.findtext(tag(ns,"ProfileToken"))=="p1"
                if self.server.v2:assert node.findtext(tag(ns,"Protocol"))=="RTSP"
                else:assert node.findtext(tag(ns,"StreamSetup")+"/"+tag(TT,"Transport")+"/"+tag(TT,"Protocol"))=="RTSP"
                uri="rtsp://embedded:NOT-A-USER-PASSWORD@0.0.0.0:8554/live?track=1"
                inner=f'<{prefix}:Uri>{uri}</{prefix}:Uri>' if self.server.v2 else f'<{prefix}:MediaUri><t:Uri>{uri}</t:Uri></{prefix}:MediaUri>'
                self.reply(envelope(f'<{prefix}:GetStreamUriResponse>{inner}</{prefix}:GetStreamUriResponse>'))
            else:raise AssertionError("unexpected action "+action)
        except BaseException as e:self.server.errors.append(repr(e));self.reply("",400)
class Server(http.server.ThreadingHTTPServer):daemon_threads=False
with tempfile.TemporaryDirectory(prefix="contour-owned-onvif-") as tmp:
    root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI ONVIF fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
    try:
        for secure,v2 in ((False,False),(True,True)):
            with Server(("127.0.0.1",0),Handler) as server:
                server.origin=("https" if secure else "http")+f"://127.0.0.1:{server.server_port}";server.v2=v2;server.requests=[];server.authorized=[];server.rejected=0;server.nonces=set();server.errors=[]
                if secure:server.socket=tls.wrap_socket(server.socket,server_side=True)
                listener=threading.Thread(target=server.serve_forever);listener.start()
                try:
                    args=[str(test),server.origin,"media2" if v2 else "media1"]
                    if secure:
                        subprocess.run(args+["reject"],check=True,timeout=25);assert not server.requests,"untrusted camera accepted HTTP"
                        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15);trusted=True
                    subprocess.run(args+["full"],check=True,timeout=75);assert not server.errors,server.errors
                    expected=[("/device","GetDeviceInformation"),("/device","GetCapabilities")]+([("/device","GetServices")] if v2 else [])+[("/media","GetProfiles"),("/media","GetStreamUri"),("/foreign","GetDeviceInformation"),("/foreign","GetCapabilities")]
                    assert server.authorized==expected,server.authorized
                    assert server.rejected==1,server.rejected
                    assert len(server.requests)==2*len(expected)+2,server.requests
                finally:server.shutdown();listener.join()
        print("PASS owned ONVIF Media1/Media2 HTTP Digest + WS-Security + TLS")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
