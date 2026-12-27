# Isolated hosted Windows HTTPS fixture. No real router, public traffic, or OS changes outside test cert.
import base64,hashlib,http.server,json,os,pathlib,shutil,ssl,subprocess,sys,tempfile,threading
assert os.environ.get("GITHUB_ACTIONS")=="true" and os.environ.get("RUNNER_ENVIRONMENT")=="github-hosted"
openssl=shutil.which("openssl")
if not openssl:
 p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
 if p.is_file():openssl=str(p)
assert openssl
user="fixture-user";secret="fixture-password";token="1234567890abcdef1234567890abcdef"
basic="Basic "+base64.b64encode((user+":"+secret).encode()).decode()
routes=["/rest/system/identity","/rest/system/resource","/rest/interface","/rest/ip/dhcp-server/lease"]
class Handler(http.server.BaseHTTPRequestHandler):
 def log_message(self,*_):pass
 def send_json(self,value,code=200):
  body=json.dumps(value).encode();self.send_response(code);self.send_header("Content-Type","application/json");self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body)
 def do_GET(self):
  self.server.requests.append(self.path)
  assert self.path in routes and self.headers.get("Authorization")==basic and not self.headers.get("Cookie") and not self.headers.get("Proxy-Authorization")
  mode=self.server.mode
  if mode=="redirect":
   self.send_response(302);self.send_header("Location",f"https://127.0.0.1:{self.server.server_port}/never");self.end_headers();return
  if mode=="oversize":
   self.send_response(200);self.send_header("Content-Length",str(1024*1024+1));self.end_headers();return
  if mode=="partial" and self.path==routes[-1]:self.send_json({"reason":"ACL"},403);return
  value={routes[0]:[{"name":"Owned RouterOS","password":secret}],routes[1]:[{"board-name":"Fixture","version":"7.20","uptime":"22s"}],routes[2]:[{"name":"ether1","type":"ether","running":"true"}],routes[3]:[{"host-name":secret,"address":"192.168.1.77","mac-address":"AA:BB:CC:DD:EE:FF","status":"bound"}]}[self.path]
  self.send_json(value)
 def do_POST(self):
  assert self.path=="/ubus" and not self.headers.get("Authorization") and not self.headers.get("Cookie") and not self.headers.get("Proxy-Authorization")
  n=int(self.headers["Content-Length"]);assert 0<n<=4096
  j=json.loads(self.rfile.read(n));assert j["jsonrpc"]=="2.0" and j["id"]==1 and j["method"]=="call"
  session,obj,method,args=j["params"];operation=obj+"."+method;self.server.requests.append(operation)
  def reply(value,code=0,rid=1):
   self.send_json({"jsonrpc":"2.0","id":rid,"result":[code,value]})
  if operation=="session.login":assert session=="0"*32 and args=={"username":user,"password":secret,"timeout":60};reply({"ubus_rpc_session":token});return
  assert session==token
  if operation=="session.destroy":assert args=={"ubus_rpc_session":token};reply({});return
  if self.server.mode=="wrong-id":reply({},rid=2);return
  if operation=="system.board":assert args=={};reply({"hostname":"Owned OpenWrt","model":"Fixture","release":{"distribution":"OpenWrt","version":"24.10"}})
  elif operation=="system.info":assert args=={};reply({"uptime":12})
  elif operation=="network.interface.dump":assert args=={};reply({"interface":[{"interface":"lan","proto":"static","up":True,"ipv4-address":[{"address":"192.168.1.1"}]}]})
  elif operation=="luci-rpc.getDHCPLeases":
   assert args=={"family":4}
   if self.server.mode=="openwrt-fallback":reply({},code=6)
   else:reply({"dhcp_leases":[{"hostname":token,"ipaddr":"192.168.1.88","mac":"AA:BB:CC:DD:EE:FF"}]})
  elif operation=="dhcp.ipv4leases":
   assert args=={};reply({"device":{"lan":{"leases":[{"hostname":"one","address":"192.168.1.99"}]}}})
  else:raise AssertionError("Unexpected RPC")
with tempfile.TemporaryDirectory(prefix="contour-router-tls-") as tmp:
 root=pathlib.Path(tmp);cert=root/"cert.pem";key=root/"key.pem";der=root/"cert.cer";trusted=False
 subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour router CI fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
 wrong=root/"wrong.pem";wrong_key=root/"wrong.key"
 subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(wrong_key),"-out",str(wrong),"-days","1","-subj","/CN=Unrelated router trust fixture","-addext","basicConstraints=critical,CA:TRUE"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 thumb=hashlib.sha1(der.read_bytes()).hexdigest();tls=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);tls.load_cert_chain(cert,key)
 try:
  with http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler) as server:
   server.socket=tls.wrap_socket(server.socket,server_side=True);server.mode="routeros";server.requests=[]
   thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
   def run(mode,expected,pem=None):
    server.mode=mode;server.requests.clear();args=[sys.argv[1],str(server.server_port),mode]
    if pem is not None:args.append(str(pem))
    subprocess.run(args,check=True,timeout=45)
    assert server.requests==expected,(mode,server.requests,expected)
   run("untrusted",[])
   run("custom-ca",routes,cert)
   run("wrong-ca",[],wrong)
   run("untrusted",[])
   subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=20);trusted=True
   run("routeros",routes)
   run("partial",routes)
   normal=["session.login","system.board","system.info","network.interface.dump","luci-rpc.getDHCPLeases"]
   run("openwrt",normal+["session.destroy"])
   run("openwrt-fallback",normal+["dhcp.ipv4leases","session.destroy"])
   run("wrong-id",["session.login","system.board","session.destroy"])
   run("redirect",[routes[0]])
   run("oversize",[routes[0]])
   run("cancel",[])
   server.shutdown();thread.join(2)
 finally:
  if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=20)
print("PASS actual owned RouterOS and OpenWrt HTTPS, ACL, fallback, session cleanup, strict TLS/redirect/size/cancel")
