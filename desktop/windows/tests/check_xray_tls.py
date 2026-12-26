import json,socket,subprocess,time,pathlib,threading,http.server,tempfile,sys,shutil,os
# Isolated synthetic TLS fixtures; no production keys, external servers or system trust changes.
GENERATOR=pathlib.Path(sys.argv[1]).resolve();XRAY=pathlib.Path(sys.argv[2]).resolve()
work=tempfile.TemporaryDirectory(prefix='contour-tls-fixtures-');ROOT=pathlib.Path(work.name)
openssl=shutil.which('openssl')
if not openssl and os.name=='nt':
 candidate=pathlib.Path(os.environ.get('ProgramFiles',r'C:\\Program Files'))/'Git'/'usr'/'bin'/'openssl.exe'
 if candidate.is_file():openssl=str(candidate)
if not openssl:raise RuntimeError('OpenSSL test utility unavailable (not an application dependency)')
subprocess.run([str(GENERATOR),'--emit',str(ROOT/'configs')],check=True,timeout=30)
subprocess.run([openssl,'req','-x509','-newkey','rsa:2048','-nodes','-keyout',str(ROOT/'fixture-key.pem'),'-out',str(ROOT/'fixture-cert.pem'),'-days','1','-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost','-addext','basicConstraints=critical,CA:TRUE'],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=30)
class H(http.server.BaseHTTPRequestHandler):
 def do_GET(self):
  self.send_response(200);self.send_header('Content-Length',str(len(b'contour-owned-test')));self.end_headers();self.wfile.write(b'contour-owned-test')
 def log_message(self,*a):pass
server=http.server.ThreadingHTTPServer(('127.0.0.1',0),H)
threading.Thread(target=server.serve_forever,daemon=True).start()
def port():
 with socket.socket() as s:s.bind(('127.0.0.1',0));return s.getsockname()[1]
def wait(p,port):
 for _ in range(100):
  if p.poll() is not None:raise RuntimeError('core exited')
  try:
   with socket.create_connection(('127.0.0.1',port),.2):return
  except OSError:time.sleep(.05)
 raise RuntimeError('listener missing')
def read(s,n):
 b=b''
 while len(b)<n:
  x=s.recv(n-len(b))
  if not x:raise RuntimeError('SOCKS closed')
  b+=x
 return b
def run(name):
 cfg=json.loads((ROOT/'configs'/f'{name}.json').read_text())
 proxyport,serverport=port(),port()
 while proxyport==serverport:serverport=port()
 cfg['inbounds'][0]['port']=proxyport
 upstream=cfg['outbounds'][1]
 upstream['settings']['address']='127.0.0.1'
 upstream['settings']['port']=serverport
 stream=upstream.get('streamSettings')
 srvstream=None
 if stream is not None:
  stream['tlsSettings']['serverName']='localhost'
  stream['tlsSettings']['certificates']=[{'certificateFile':str(ROOT/'fixture-cert.pem'),'usage':'verify'}]
  stream['tlsSettings']['disableSystemRoot']=True
  srvstream=json.loads(json.dumps(stream));srvstream['tlsSettings']={'certificates':[{'certificateFile':str(ROOT/'fixture-cert.pem'),'keyFile':str(ROOT/'fixture-key.pem')}]}
  if name=='tls-ws':
   stream['wsSettings']['host']='localhost';srvstream['wsSettings']['host']='localhost'
  if name=='tls-httpupgrade':
   stream['httpupgradeSettings']['host']='localhost';srvstream['httpupgradeSettings']['host']='localhost'
 protocol=upstream['protocol']
 if protocol=='http':
  settings={'users':[{'user':'user','pass':'pass'}]}
 elif protocol=='trojan':
  settings={'clients':[{'password':'fixture-secret'}]}
 elif protocol=='shadowsocks':
  settings={'method':'aes-128-gcm','password':'fixture-secret','network':'tcp'}
 elif protocol=='vmess':
  settings={'clients':[{'id':'12345678-1234-1234-1234-123456789abc','security':'auto'}]}
 else:
  settings={'clients':[{'id':'12345678-1234-1234-1234-123456789abc','flow':'xtls-rprx-vision' if name=='tls-tcp' else ''}],'decryption':'none'}
 inbound={'listen':'127.0.0.1','port':serverport,'protocol':protocol,'settings':settings}
 if srvstream is not None:inbound['streamSettings']=srvstream
 srv={'log':{'loglevel':'warning'},'inbounds':[inbound],'outbounds':[{'protocol':'freedom','settings':{'firewall':[{'action':'allow','network':'tcp','ip':['127.0.0.1/32'],'port':str(server.server_port)},{'action':'block'}]}}]}
 ps=[]
 try:
  for label,data,pn in [('server',srv,serverport),('client',cfg,proxyport)]:
   f=ROOT/f'{name}-{label}.json';f.write_text(json.dumps(data))
   with (ROOT/f'{name}-{label}.log').open('wb') as log:
    proc=subprocess.Popen([str(XRAY),'run','-config',str(f)],stdout=log,stderr=log);ps.append(proc);wait(proc,pn)
  with socket.create_connection(('127.0.0.1',proxyport),3) as s:
   s.settimeout(5);s.sendall(b'\x05\x01\x02');assert read(s,2)==b'\x05\x02'
   u=b'contour';pw=b'synthetic-password';s.sendall(bytes([1,len(u)])+u+bytes([len(pw)])+pw);assert read(s,2)==b'\x01\x00'
   s.sendall(b'\x05\x01\x00\x01\x7f\x00\x00\x01'+server.server_port.to_bytes(2,'big'));r=read(s,4);assert r[1]==0,r
   n={1:6,4:18}.get(r[3]);read(s,n if n else read(s,1)[0]+2)
   s.sendall(b'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n')
   response=b''
   while b'contour-owned-test' not in response:
    data=s.recv(4096)
    if not data:break
    response+=data
   assert b'HTTP/1.0 200' in response and b'contour-owned-test' in response,response
  print('PASS',name,flush=True)
 finally:
  for p in ps:
   p.terminate()
  for p in ps:
   try:p.wait(5)
   except subprocess.TimeoutExpired:p.kill();p.wait()
failed=0
for name in ['tls-tcp','tls-ws','tls-grpc','tls-httpupgrade','tls-xhttp','https-proxy','trojan-tls','ss-aead','vmess-tls']:
 try:run(name)
 except Exception as e:
  failed+=1;print('FAIL',name,repr(e),flush=True)
  for p in ROOT.glob(name+'-*.log'): print(p.name,p.read_text()[-1000:])
server.shutdown();server.server_close();work.cleanup()
raise SystemExit(1 if failed else 0)
