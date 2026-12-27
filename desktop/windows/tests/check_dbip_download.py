# Disposable Windows TLS fixture, no request to DB-IP or public hosts.
import gzip,hashlib,http.server,os,pathlib,shutil,ssl,subprocess,sys,tempfile,threading
assert os.environ.get("GITHUB_ACTIONS")=="true" and os.environ.get("RUNNER_ENVIRONMENT")=="github-hosted"
openssl=shutil.which("openssl")
if not openssl:
 p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
 if p.is_file():openssl=str(p)
assert openssl
data=gzip.compress(b"198.51.100.0,198.51.100.255,64496,Owned Provider\n2001:db8::,2001:db8::ffff,64497,Owned V6\n")
dec="/free/dbip-asn-lite-2026-12.csv.gz";nov="/free/dbip-asn-lite-2026-11.csv.gz"
class Handler(http.server.BaseHTTPRequestHandler):
 def log_message(self,*_):pass
 def do_GET(self):
  self.server.requests.append(self.path)
  assert self.path in (dec,nov) and not self.headers.get("Authorization") and not self.headers.get("Cookie")
  mode=self.server.mode
  if mode in ("download","unchanged") and self.path==dec:self.send_error(404);return
  if mode=="redirect":self.send_response(302);self.send_header("Location","https://127.0.0.1:1/never");self.end_headers();return
  if mode=="rate":self.send_error(429);return
  body=data if mode!="corrupt" else b"\x1f\x8b\x08\x00"
  self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers()
  try:self.wfile.write(body)
  except OSError:pass
with tempfile.TemporaryDirectory(prefix="contour-dbip-tls-") as tmp:
 root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
 installed=root/"data";installed.mkdir()
 subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour DB-IP CI fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
 thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
 try:
  with http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler) as server:
   server.socket=tls.wrap_socket(server.socket,server_side=True);server.mode="download";server.requests=[]
   thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
   def run(mode):subprocess.run([sys.argv[1],str(server.server_port),mode,str(installed)],check=True,timeout=45)
   run("untrusted");assert not server.requests,"Untrusted TLS reached HTTP"
   subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=20);trusted=True
   run("download");assert server.requests==[dec,nov],server.requests
   server.mode="unchanged";run("unchanged");assert server.requests==[dec,nov,dec]
   for mode in ("corrupt","redirect","rate"):
    server.mode=mode;run(mode)
   assert server.requests==[dec,nov,dec,dec,dec,dec],server.requests
   run("cancel");assert len(server.requests)==6
   server.shutdown();thread.join(2)
 finally:
  if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=20)
print("PASS HTTPS monthly fallback, no duplicate download, untrusted TLS/redirect/429/corrupt/cancel preserve database")
