"""Owned loopback fixture. Run in an isolated CI network namespace for privileged ports."""
import socket,struct,subprocess,threading,time,sys,os,queue
from pathlib import Path
HOST="127.0.0.2"
BINARY=str(Path(sys.argv[1]).resolve())
UNPRIVILEGED="--unprivileged" in sys.argv
DNS_PORT=18553 if UNPRIVILEGED else 53
HTTPS_PORT=18443 if UNPRIVILEGED else 443
def recv_exact(sock,n):
 data=b""
 while len(data)<n:
  part=sock.recv(n-len(data))
  if not part:raise RuntimeError('EOF')
  data+=part
 return data
def parse_reply(s):
 head=recv_exact(s,4); assert head[0]==5 and head[1]==0,head
 if head[3]==1: host=socket.inet_ntop(socket.AF_INET,recv_exact(s,4))
 elif head[3]==4:host=socket.inet_ntop(socket.AF_INET6,recv_exact(s,16))
 elif head[3]==3:host=recv_exact(s,recv_exact(s,1)[0]).decode()
 else:raise RuntimeError(head)
 port=struct.unpack("!H",recv_exact(s,2))[0]
 return host,port
def request(port,cmd,target,dp):
 s=socket.create_connection(("127.0.0.1",port),timeout=2);s.sendall(b"\x05\x01\x00");assert recv_exact(s,2)==b"\x05\x00"
 s.sendall(bytes((5,cmd,0,1))+socket.inet_aton(target)+struct.pack("!H",dp));return s,parse_reply(s)
def start(block):
 with socket.socket() as x:x.bind(("127.0.0.1",0));port=x.getsockname()[1]
 args=[BINARY,"-i127.0.0.1",f"-p{port}"]+(["--contour-block-udp443"] if block else [])
 p=subprocess.Popen(args,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE,text=True,env={**os.environ,"CONTOUR_TRAFFIC":"1"})
 samples=queue.Queue()
 def reader():
  for line in p.stderr:
   if line.startswith("CONTOUR_TRAFFIC_V1 "):samples.put(tuple(map(int,line.split()[1:])))
 threading.Thread(target=reader,daemon=True).start()
 p.samples=samples
 for i in range(100):
  if p.poll() is not None:raise RuntimeError("engine exit")
  try:
   with socket.create_connection(("127.0.0.1",port),.05) as s: pass
   return p,port
  except OSError:time.sleep(.02)
 raise RuntimeError("not listening")
def udp_request(proxy_port,target_port):
 s, (relay,relayport)=request(proxy_port,3,"0.0.0.0",0)
 if relay in ("0.0.0.0","::"):relay="127.0.0.1"
 with s,socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as u:
  u.settimeout(.8);u.sendto(b"\0\0\0\1"+socket.inet_aton(HOST)+struct.pack("!H",target_port)+b"owned-udp",(relay,relayport))
  try:return u.recv(4096).endswith(b"echo-owned-udp")
  except socket.timeout:return False
hits={DNS_PORT:0,HTTPS_PORT:0};stop=threading.Event()
sockets=[];threads=[]
def echo_udp(s,port):
 s.settimeout(.1)
 while not stop.is_set():
  try:data,addr=s.recvfrom(1024)
  except socket.timeout:continue
  except OSError:break
  hits[port]+=1;s.sendto(b"echo-"+data,addr)
def echo_tcp(s):
 s.settimeout(.1)
 while not stop.is_set():
  try:c,_=s.accept()
  except socket.timeout:continue
  except OSError:break
  with c:
   c.settimeout(1)
   try:c.sendall(b"echo-"+c.recv(1024))
   except OSError:pass
try:
 for port in (DNS_PORT,HTTPS_PORT):
  u=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);u.bind((HOST,port));sockets.append(u);t=threading.Thread(target=echo_udp,args=(u,port),daemon=True);t.start();threads.append(t)
 t=socket.socket(socket.AF_INET,socket.SOCK_STREAM);t.bind((HOST,HTTPS_PORT));t.listen(4);sockets.append(t);threading.Thread(target=echo_tcp,args=(t,),daemon=True).start()
 for block in (False,True):
  p,port=start(block)
  try:
   assert p.samples.get(timeout=3)==(0,0),"Handshake must not increment payload"
   before=hits.copy()
   assert udp_request(port,DNS_PORT),"Owned non-HTTPS UDP lost"
   actual443=udp_request(port,HTTPS_PORT)
   should_block=block and not UNPRIVILEGED
   assert actual443!=should_block,(block,actual443)
   assert hits[HTTPS_PORT]-before[HTTPS_PORT]==(0 if should_block else 1),(block,hits,before)
   s,_=request(port,1,HOST,HTTPS_PORT)
   with s:s.sendall(b"owned-tcp");assert recv_exact(s,len(b"echo-owned-tcp"))==b"echo-owned-tcp"
   expected=(len(b"owned-tcp")+len(b"owned-udp")*(1+int(actual443)),len(b"echo-owned-tcp")+len(b"echo-owned-udp")*(1+int(actual443)))
   latest=None
   deadline=time.monotonic()+4
   while time.monotonic()<deadline:
    latest=p.samples.get(timeout=3)
    if latest==expected:break
   assert latest==expected,(expected,latest)
   assert p.samples.get(timeout=3)==expected,"Idle heartbeat must preserve totals"
   print(f"traffic={latest} block={block} owned UDP {DNS_PORT}=True UDP {HTTPS_PORT}={actual443} TCP {HTTPS_PORT}=True")
  finally:
   p.terminate()
   try:p.wait(timeout=2)
   except subprocess.TimeoutExpired:p.kill();p.wait(timeout=2)
finally:
 stop.set()
 for s in sockets:s.close()
