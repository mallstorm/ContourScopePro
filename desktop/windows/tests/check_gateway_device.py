# Explicit owned localhost only; install/remove one exact short-lived cert on disposable hosted runner.
import hashlib,http.server,os,pathlib,shutil,socket,ssl,subprocess,sys,tempfile,threading,time
assert os.environ.get("GITHUB_ACTIONS")=="true" and os.environ.get("RUNNER_ENVIRONMENT")=="github-hosted"
openssl=shutil.which("openssl")
if not openssl:
 p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
 if p.is_file():openssl=str(p)
assert openssl
errors=[]
class Handler(http.server.BaseHTTPRequestHandler):
 def log_message(self,*_):pass
 def do_GET(self):
  try:
   self.server.requests.append(self.path)
   assert self.headers.get("Host")==f"127.0.0.1:{self.server.server_port}"
   assert not self.headers.get("Authorization") and not self.headers.get("Cookie") and not self.headers.get("Proxy-Authorization")
   mode=self.server.mode
   if mode=="main" and self.path=="/igd.xml":
    body=b"<root xmlns='urn:schemas-upnp-org:device-1-0'><URLBase>http://127.0.0.2/never</URLBase><device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:2</deviceType><friendlyName>Owned gateway</friendlyName><manufacturer>Fixture manufacturer</manufacturer><modelName>Fixture 188.22</modelName><serviceList><service><controlURL>http://127.0.0.2/never</controlURL></service></serviceList></device></root>"
    code=200;mime="text/xml"
   elif mode in ("main","tls","peer","peer-tls") and self.path=="/":body=b"<html>Owned local web response</html>";code=200;mime="text/html; charset=utf-8"
   elif mode=="redirect" and self.path=="/":body=b"";code=302;mime="text/plain"
   elif mode=="login" and self.path=="/":body=b"Authentication required";code=401;mime="text/plain"
   elif mode=="json" and self.path=="/":body=b"{}";code=200;mime="application/json"
   elif mode=="empty" and self.path=="/":body=b"";code=204;mime="text/html"
   else:raise AssertionError((mode,self.path))
   self.send_response(code);self.send_header("Content-Type",mime);self.send_header("Content-Length",str(len(body)))
   if code==302:self.send_header("Location","http://127.0.0.2/never")
   if code==401:self.send_header("WWW-Authenticate",'Basic realm="owned-fixture"')
   self.end_headers();self.wfile.write(body)
  except Exception as e:errors.append(f"HTTP {self.server.mode} {self.path}: {type(e).__name__}: {e}");raise
with tempfile.TemporaryDirectory(prefix="contour-igd-owner-") as tmp:
 root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";receipt=root/"revoked-first-datagram"
 subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour owned gateway CI fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
 thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key);servers={};threads=[];trusted=False;stop=threading.Event();counts={}
 with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as udp:
  udp.bind(("127.0.0.1",0));udp.settimeout(.2)
  try:
   for mode in ("main","redirect","tls","login","json","empty","peer","peer-tls"):
    srv=http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler);srv.mode=mode;srv.requests=[]
    if mode in ("tls","peer-tls"):srv.socket=tls.wrap_socket(srv.socket,server_side=True)
    servers[mode]=srv;th=threading.Thread(target=srv.serve_forever,daemon=True);th.start();threads.append(th)
   def packet(st,location):
    return ("HTTP/1.1 200 OK\r\nLOCATION: "+location+"\r\nST: "+st+"\r\nUSN: uuid:owned-fixture::"+st+"\r\nSERVER: owned\r\n\r\n").encode()
   def udp_worker():
    try:
     while not stop.is_set():
      try:q,source=udp.recvfrom(8192)
      except socket.timeout:continue
      assert source[0]=="127.0.0.1" and q.startswith(b"M-SEARCH * HTTP/1.1\r\n")
      st=next(x[4:] for x in q.decode().split("\r\n") if x.startswith("ST: "))
      assert st in ("urn:schemas-upnp-org:device:InternetGatewayDevice:1","urn:schemas-upnp-org:device:InternetGatewayDevice:2")
      counts[st]=counts.get(st,0)+1
      if st.endswith(":1") and counts[st]==2:
       # The native owner is deliberately revoked immediately after this
       # receipt, before it reads responses. Do not send to its closing port.
       # Continue listening: the exact counts still reject any later request.
       receipt.write_text("received");continue
      location="http://127.0.0.1:"+str(servers["main"].server_port)+"/igd.xml"
      for item in (packet(st,location),packet(st,location),packet(st,"http://127.0.0.2/never"),packet(st,location+"?token=forbidden"),packet("urn:schemas-upnp-org:service:ContentDirectory:1",location)):
       udp.sendto(item,source)
    except Exception as e:errors.append(f"UDP IGD counts {counts}: {type(e).__name__}: {e}")
   th=threading.Thread(target=udp_worker,daemon=True);th.start()
   args=[sys.argv[1],str(udp.getsockname()[1])]+[str(servers[m].server_port) for m in ("main","redirect","tls","login","json","empty")]+[str(receipt)]
   subprocess.run(args,check=True,timeout=45);time.sleep(.25)
   assert counts=={"urn:schemas-upnp-org:device:InternetGatewayDevice:1":2,"urn:schemas-upnp-org:device:InternetGatewayDevice:2":1},counts
   assert servers["main"].requests==["/igd.xml","/"] and servers["redirect"].requests==["/","/"] and servers["tls"].requests==[] and servers["login"].requests==["/"] and servers["json"].requests==["/"] and servers["empty"].requests==["/"],{m:s.requests for m,s in servers.items()}
   subprocess.run([sys.argv[1],"peer"]+[str(servers[m].server_port) for m in ("peer","redirect","peer-tls","login","json","empty")],check=True,timeout=20)
   assert servers["peer"].requests==["/"] and servers["peer-tls"].requests==[] and servers["redirect"].requests==["/","/","/"] and servers["login"].requests==["/","/"] and servers["json"].requests==["/","/"] and servers["empty"].requests==["/","/"] and servers["main"].requests==["/igd.xml","/"],{m:s.requests for m,s in servers.items()}
   subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL);trusted=True
   subprocess.run([sys.argv[1],"trusted",str(servers["tls"].server_port)],check=True,timeout=20)
   assert servers["tls"].requests==["/"],servers["tls"].requests
   subprocess.run([sys.argv[1],"peer-trusted",str(servers["peer-tls"].server_port)],check=True,timeout=20)
   assert servers["peer-tls"].requests==["/"],servers["peer-tls"].requests
   subprocess.run(["certutil","-f","-delstore","Root",thumb],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL);trusted=False
   subprocess.run([sys.argv[1],"untrusted",str(servers["tls"].server_port)],check=True,timeout=20)
   assert servers["tls"].requests==["/"],servers["tls"].requests
   subprocess.run([sys.argv[1],"peer-untrusted",str(servers["peer-tls"].server_port)],check=True,timeout=20)
   assert servers["peer-tls"].requests==["/"],servers["peer-tls"].requests
   assert not errors,errors
  finally:
   stop.set()
   if trusted:subprocess.run(["certutil","-f","-delstore","Root",thumb],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
   for srv in servers.values():srv.shutdown();srv.server_close()
   for thread in threads:thread.join(2)
