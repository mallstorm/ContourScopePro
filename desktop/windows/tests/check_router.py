# Isolated hosted Windows HTTPS fixture. No real router, public traffic, or OS changes outside test cert.
import base64,hashlib,http.server,json,os,pathlib,shutil,ssl,subprocess,sys,tempfile,threading,time
sys.stdout.reconfigure(encoding="utf-8",errors="backslashreplace");sys.stderr.reconfigure(encoding="utf-8",errors="backslashreplace")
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
    result=subprocess.run(args,timeout=90,capture_output=True,text=True,encoding="utf-8",errors="replace");print(result.stdout,end="");print(result.stderr,end="");result.check_returncode()
    if mode in ("custom-ca","routeros","compare","compare-trust","partial","openwrt","openwrt-fallback"):assert "VERIFIED-LEAF "+hashlib.sha256(der.read_bytes()).hexdigest() in result.stdout,(mode,result.stdout)
    assert server.requests==expected,(mode,server.requests,expected)
   run("untrusted",[])
   run("custom-ca",routes,cert)
   run("wrong-ca",[],wrong)
   run("untrusted",[])
   subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=20);trusted=True
   run("routeros",routes)
   run("approval-drift",[])
   run("approval-epoch",[])
   run("compare",routes+routes)
   run("compare-trust",routes+routes,cert)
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
 # Distinct CA and two verified leaf certificates prove that the receipt is the
 # actual leaf DER, not configured CA. Rotate only the owned second fixture.
 ca=root/"chain-ca.pem";ca_key=root/"chain-ca.key";ca_der=root/"chain-ca.der"
 crl_der=root/"owned.crl";crl_pem=root/"owned-crl.pem"
 class CrlHandler(http.server.BaseHTTPRequestHandler):
  def log_message(self,*_):pass
  def do_GET(self):
   if self.path!="/owned.crl":self.send_error(404);return
   assert not self.headers.get("Authorization");self.server.hits+=1
   data=crl_der.read_bytes();self.send_response(200);self.send_header("Content-Type","application/pkix-crl");self.send_header("Content-Length",str(len(data)));self.end_headers();self.wfile.write(data)
 crl_server=http.server.ThreadingHTTPServer(("127.0.0.1",0),CrlHandler);crl_server.hits=0
 ext=root/"leaf.ext";ext.write_text("subjectAltName=IP:127.0.0.1\nbasicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\n"+f"crlDistributionPoints=URI:http://127.0.0.1:{crl_server.server_port}/owned.crl\n",encoding="ascii")
 subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(ca_key),"-out",str(ca),"-days","1","-subj","/CN=Contour distinct owned CA","-addext","basicConstraints=critical,CA:TRUE","-addext","keyUsage=critical,keyCertSign,cRLSign"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 subprocess.run([openssl,"x509","-in",str(ca),"-outform","DER","-out",str(ca_der)],check=True)
 # Real signed CRL for the distinct issuer. Schannel's strict revocation checks
 # remain enabled; the only CDP is this owned localhost fixture.
 index=root/"crl-index.txt";index.write_text("",encoding="ascii")
 config=root/"crl.cnf";config.write_text("[ca]\ndefault_ca=owned\n[owned]\n"+f'database="{index.as_posix()}"\ncertificate="{ca.as_posix()}"\nprivate_key="{ca_key.as_posix()}"\n'+"default_md=sha256\ndefault_crl_days=1\n",encoding="ascii")
 subprocess.run([openssl,"ca","-gencrl","-config",str(config),"-out",str(crl_pem)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 subprocess.run([openssl,"crl","-in",str(crl_pem),"-outform","DER","-out",str(crl_der)],check=True)
 subprocess.run([openssl,"crl","-in",str(crl_pem),"-CAfile",str(ca),"-verify","-noout"],check=True)
 def leaf(number,with_crl=True,reuse_key=None):
  cert=root/f"leaf-{number}.pem";key=root/f"leaf-{number}.key";csr=root/f"leaf-{number}.csr";der=root/f"leaf-{number}.der";chain=root/f"leaf-{number}-chain.pem"
  if reuse_key is not None:
   key=pathlib.Path(reuse_key);subprocess.run([openssl,"req","-new","-key",str(key),"-out",str(csr),"-subj",f"/CN=Contour owned leaf {number}"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
  else:subprocess.run([openssl,"req","-new","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(csr),"-subj",f"/CN=Contour owned leaf {number}"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
  extensions=ext
  if not with_crl:
   extensions=root/"missing-crl.ext";extensions.write_text("\n".join(line for line in ext.read_text(encoding="ascii").splitlines() if not line.startswith("crlDistributionPoints="))+"\n",encoding="ascii")
  subprocess.run([openssl,"x509","-req","-in",str(csr),"-CA",str(ca),"-CAkey",str(ca_key),"-set_serial",str(number),"-days","1","-extfile",str(extensions),"-out",str(cert)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
  subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
  chain.write_bytes(cert.read_bytes()+ca.read_bytes());context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.load_cert_chain(chain,key)
  return context,hashlib.sha256(der.read_bytes()).hexdigest()
 first_tls,first_leaf=leaf(1);second_tls,second_leaf=leaf(2);same_key_tls,same_key_leaf=leaf(3,reuse_key=root/"leaf-1.key");no_crl_tls,_=leaf(4,False)
 def public_pin(leaf_num):
  pub=subprocess.check_output([openssl,"x509","-in",str(root/f"leaf-{leaf_num}.pem"),"-pubkey","-noout"])
  der=subprocess.check_output([openssl,"pkey","-pubin","-outform","DER"],input=pub)
  return "sha256//"+base64.b64encode(hashlib.sha256(der).digest()).decode()
 first_pin=public_pin(1);assert first_pin==public_pin(3) and first_pin!=public_pin(2) and same_key_leaf!=first_leaf

 assert first_leaf!=second_leaf and first_leaf!=hashlib.sha256(ca_der.read_bytes()).hexdigest()
 class RotatingServer(http.server.ThreadingHTTPServer):
  def get_request(self):
   sock,address=super().get_request();self.connections+=1
   context=no_crl_tls if self.mode=="missing-crl" else first_tls
   if self.mode=="leaf-change" and self.connections>=2:context=second_tls
   if self.mode=="pinned-preflight" and self.connections>=2:context=second_tls
   if self.mode=="pinned-spki" and self.connections>=3:context=second_tls
   if self.mode=="pinned-leaf" and self.connections>=3:context=same_key_tls
   if self.mode=="pinned-openwrt-return" and self.connections==4:context=same_key_tls
   if self.mode=="saved-rotation-before-decrypt" and self.connections>=2:context=second_tls
   if self.mode=="saved-spki-rotate" and self.connections>=4:context=second_tls
   if self.mode=="saved-leaf-rotate" and self.connections>=4:context=same_key_tls
   if self.mode=="saved-openwrt-return" and self.connections==5:context=same_key_tls
   if self.mode=="saved-ui" and self.connections==8:
    if self.requests!=routes:self.gate_failed=True
    (self.cancel_gate/"cancel-preflight-accepted").write_text("actual TCP accepted; TLS not yet started",encoding="ascii")
    deadline=time.monotonic()+12
    while not (self.cancel_gate/"cancel-preflight-release").is_file() and time.monotonic()<deadline:time.sleep(.02)
    if not (self.cancel_gate/"cancel-preflight-release").is_file():self.gate_failed=True;sock.close();raise OSError("Owned cancel gate not released")
   try:return context.wrap_socket(sock,server_side=True),address
   except: sock.close();raise
 crl_thread=threading.Thread(target=crl_server.serve_forever,daemon=True);crl_thread.start()
 try:
  with RotatingServer(("127.0.0.1",0),Handler) as server:
   server.mode="custom-chain";server.requests=[];server.connections=0
   thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
   def chain_run(mode,expected):
    server.mode=mode;server.requests.clear();server.connections=0
    result=subprocess.run([sys.argv[1],str(server.server_port),mode,str(ca)],timeout=45,capture_output=True,text=True,encoding="utf-8",errors="replace");print(result.stdout,end="");print(result.stderr,end="");result.check_returncode()
    assert server.requests==expected,(mode,server.requests,expected)
    if mode=="custom-chain":assert "VERIFIED-LEAF "+first_leaf in result.stdout,result.stdout
    if mode.startswith("pinned-"):
     assert "PREPARED-LEAF "+first_leaf in result.stdout and "PREPARED-SPKI "+first_pin in result.stdout,(mode,result.stdout)
     if mode in ("pinned-good","pinned-openwrt-good"):assert "VERIFIED-LEAF "+first_leaf in result.stdout and server.connections>=6,(mode,result.stdout,server.connections)
     if mode in ("pinned-leaf","pinned-spki"):assert server.connections>=3,(mode,server.connections)
     if mode=="pinned-openwrt-return":assert server.connections==4,(mode,server.connections)
    if mode.startswith("saved-"):
     expected_connections={"saved-decline":0,"saved-read-decline":1,"saved-wrong-trust":1,"saved-stale":1,"saved-scope":1,"saved-corrupt":2,"saved-duplicate":2,"saved-delete-exact":2,"saved-credential-swap":3,"saved-rotation-before-decrypt":2,"saved-good":7,"saved-openwrt-good":9,"saved-spki-rotate":4,"saved-leaf-rotate":4,"saved-openwrt-return":5}[mode]
     assert server.connections==expected_connections,(mode,server.connections,expected_connections)
     print("PASS exact owned saved profile TLS connections",mode,server.connections,"HTTP requests",len(server.requests))
   try:
    chain_run("missing-crl",[])
    chain_run("custom-chain",routes)
    chain_run("leaf-change",routes[:2])
    chain_run("pinned-good",routes)
    chain_run("pinned-network",[])
    chain_run("pinned-identity",[])
    chain_run("pinned-trust",[])
    chain_run("pinned-preflight",[])
    chain_run("pinned-spki",[])
    chain_run("pinned-leaf",[])
    chain_run("pinned-openwrt-good",normal+["session.destroy"])
    chain_run("pinned-openwrt-return",["session.login"])
    chain_run("saved-decline",[])
    chain_run("saved-read-decline",[])
    chain_run("saved-wrong-trust",[])
    chain_run("saved-stale",[])
    chain_run("saved-duplicate",[])
    chain_run("saved-delete-exact",[])
    chain_run("saved-credential-swap",[])
    chain_run("saved-scope",[])
    chain_run("saved-corrupt",[])
    chain_run("saved-rotation-before-decrypt",[])
    chain_run("saved-good",routes)
    chain_run("saved-openwrt-good",normal+["session.destroy"])
    chain_run("saved-spki-rotate",[])
    chain_run("saved-leaf-rotate",[])
    chain_run("saved-openwrt-return",["session.login"])
    assert len(sys.argv)==5
    server.mode="saved-ui";server.requests.clear();server.connections=0
    ui_evidence=root/"saved-ui";ui_evidence.mkdir();server.cancel_gate=ui_evidence;server.gate_failed=False
    result=subprocess.run([sys.argv[3],sys.argv[2],str(ui_evidence),"--router-profile",str(server.server_port),str(ca)],timeout=120,capture_output=True,text=True,encoding="utf-8",errors="replace")
    print(result.stdout,end="");print(result.stderr,end="");result.check_returncode()
    assert not server.gate_failed and server.requests==routes and server.connections==8,("saved-ui",server.connections,server.requests,server.gate_failed)
    dest=pathlib.Path(sys.argv[4]);dest.mkdir(parents=True,exist_ok=True)
    for name in ("router-saved-profile-ui.png","router-saved-profile-read.png","router-saved-profile-locked.png","router-saved-profile-ui.txt","router-saved-profile-cancelled.png","router-saved-profile-cancelled.txt"):
     shutil.copy2(ui_evidence/name,dest/name)
    print("PASS actual owned saved Router UI TLS connections",server.connections,"HTTP requests",len(server.requests),"; positive 7 TLS/4 HTTP; actual hidden saved read held 1 TLS/0 HTTP; decline/save/delete/locked issued no HTTP")

   finally:
    server.shutdown();thread.join(2)
  assert crl_server.hits>0, 'Strict Schannel fixture did not request its owned signed CRL'
  print('PASS owned signed CA CRL actual localhost requests',crl_server.hits)
 finally:
  crl_server.shutdown();crl_thread.join(2);crl_server.server_close()
print("PASS actual owned RouterOS and OpenWrt HTTPS, ACL, fallback, session cleanup, strict TLS/redirect/size/cancel, distinct leaf DER and changed leaf stops further requests")
