"""Disposable Windows CI, owned TCP/UDP fixture. No external test targets."""
import ctypes,os,pathlib,queue,shutil,socket,socketserver,subprocess,sys,tempfile,threading,uuid
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
core,client,supervisor=map(lambda x:pathlib.Path(x).resolve(),sys.argv[1:4])
TARGET="198.18.100.2"
def exact(conn,n):
    data=b""
    while len(data)<n:
        part=conn.recv(n-len(data))
        if not part:raise RuntimeError("Incomplete SOCKS4 message")
        data+=part
    return data
class Fixture(socketserver.BaseRequestHandler):
    def handle(self):
        conn=self.request;conn.settimeout(5)
        try:
            head=exact(conn,8);user=b""
            while len(user)<128:
                ch=exact(conn,1)
                if ch==b"\0":break
                user+=ch
            if head[:2]!=b"\x04\x01" or head[4:8]!=socket.inet_aton(TARGET) or int.from_bytes(head[2:4],"big")!=18479 or user!=b"fixture-user":
                conn.sendall(b"\x00\x5b"+head[2:]);return
            self.server.count+=1
            conn.sendall(b"\x00\x5a"+head[2:]);request=b""
            while b"\r\n\r\n" not in request and len(request)<8192:request+=exact(conn,1)
            if b"GET /fixture " not in request:raise RuntimeError("Wrong fixture request")
            body=b"contour-tun-owned-fixture"
            conn.sendall(b"HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body)
        except (OSError,RuntimeError):return
class Server(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True;block_on_close=True
def exercise(server,root):
    allowed=root/"allowed.exe";denied=root/"denied.exe";shutil.copy2(client,allowed);shutil.copy2(client,denied)
    guid=str(uuid.uuid4());log=root/"unused.log"
    proc=subprocess.Popen([str(supervisor),str(core),"ContourLabFull-"+guid[:8],guid,str(allowed),str(denied),str(server.server_address[1]),"https://127.0.0.1:18480/dns-query",str(log),"--singbox"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,bufsize=1)
    queue_out=queue.Queue();lines=[]
    def reader():
        try:
            for line in proc.stdout:
                line=line.strip();lines.append(line);queue_out.put(line)
        finally:queue_out.put(None)
    reader_thread=threading.Thread(target=reader,name="supervisor-output");reader_thread.start()
    ready=False
    try:
        while True:
            line=queue_out.get(timeout=55)
            if line is None:raise RuntimeError("Full supervisor exited: "+str(lines))
            if line=="READY":ready=True;break
        result=subprocess.run([str(allowed),TARGET,"18479"],capture_output=True,text=True,timeout=12)
        assert result.returncode==0,(result.stdout,result.stderr,lines)
        assert server.count==1,"Selected route did not reach owned SOCKS4 fixture"
        denied_result=subprocess.run([str(denied),TARGET,"18479"],capture_output=True,text=True,timeout=12)
        assert denied_result.returncode!=0 and server.count==1,"Denied process reached bridge"
        denied_udp=subprocess.run([str(allowed),TARGET,"18479","udp"],capture_output=True,text=True,timeout=12)
        assert denied_udp.returncode!=0 and server.count==1,"TCP-only bridge allowed UDP"
    finally:
        if proc.poll() is None:
            try:proc.stdin.write("STOP\n");proc.stdin.flush()
            except OSError:pass
            try:proc.wait(55)
            except subprocess.TimeoutExpired:proc.kill();proc.wait()
        reader_thread.join(timeout=10)
        if reader_thread.is_alive():raise RuntimeError("Supervisor output reader failed to terminate")
        proc.stdin.close();proc.stdout.close()
        print("\n".join(lines),flush=True)
    assert ready and proc.returncode==0 and "STOPPED" in lines,"Tunnel rollback not confirmed"
    print("PASS selected process through actual native sing-box SOCKS4, deny other process/UDP, baseline restored")

with Server(("127.0.0.1",0),Fixture) as server,tempfile.TemporaryDirectory(prefix="contour-sing-tun-") as temp:
    server.count=0
    listener=threading.Thread(target=server.serve_forever,name="owned-socks4-fixture")
    listener.start()
    try:exercise(server,pathlib.Path(temp))
    finally:
        server.shutdown()
        listener.join(timeout=10)
        if listener.is_alive():raise RuntimeError("Fixture listener failed to terminate")
