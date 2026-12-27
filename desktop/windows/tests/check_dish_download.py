# Owned HTTPS fixture; no real GitHub request or user traffic.
import ctypes, hashlib, http.server, os, pathlib, shutil, ssl, subprocess, sys, tempfile, threading
assert os.environ.get("GITHUB_ACTIONS")=="true" and os.environ.get("RUNNER_ENVIRONMENT")=="github-hosted", "disposable hosted CI only"
openssl=shutil.which("openssl")
if not openssl:
 p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
 if p.is_file():openssl=str(p)
assert openssl
data=b"eDVB services /4/\ntransponders\n00c00000:0001:0002\n s 12345000:27500000:0:3:360:0:0\n/\nend\nservices\n0001:00c00000:0001:0002:1:0\nOwned DVB fixture\np:Owned\nend\n"
class Handler(http.server.BaseHTTPRequestHandler):
 def do_GET(self):
  self.server.requests.append(self.path)
  assert self.path=="/lamedb" and not self.headers.get("Authorization") and not self.headers.get("Cookie")
  if self.server.mode=="redirect":
   self.send_response(302);self.send_header("Location","https://127.0.0.1:1/never");self.end_headers();return
  self.send_response(200);self.send_header("Content-Type","text/html" if self.server.mode=="mime" else "text/plain; charset=utf-8");self.send_header("Content-Length",str(len(data)));self.end_headers();self.wfile.write(data)
 def log_message(self,*_): pass
with tempfile.TemporaryDirectory() as tmp:
 root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
 subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI DVB fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
 thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
 try:
  with http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler) as server:
   server.socket=tls.wrap_socket(server.socket,server_side=True);server.mode="ok";server.requests=[]
   thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
   args=[sys.argv[1],str(server.server_port)]
   subprocess.run(args+["reject"],check=True,timeout=30);assert not server.requests,"untrusted TLS reached HTTP"
   subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=20);trusted=True
   subprocess.run(args+["ok"],check=True,timeout=30);assert server.requests==["/lamedb"]
   for mode in ("redirect","mime"):
    server.mode=mode;subprocess.run(args+["reject"],check=True,timeout=30)
   assert server.requests==["/lamedb"]*3
   server.shutdown();thread.join(2)
 finally:
  if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=20)
