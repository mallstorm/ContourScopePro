"""Owned TCP RFB fixture. Only synthetic pixels and input, no real remote desktop."""
import socketserver,struct,subprocess,sys,threading
def exact(sock,n):
    data=b""
    while len(data)<n:
        chunk=sock.recv(n-len(data))
        if not chunk:raise EOFError()
        data+=chunk
    return data
def rect(x,y,w,h,enc,payload=b""):return struct.pack("!4Hi",x,y,w,h,enc)+payload
def update(*rects):return b"\0\0"+struct.pack("!H",len(rects))+b"".join(rects)
class Fixture(socketserver.BaseRequestHandler):
    def handle(self):
        s=self.request;s.settimeout(10);mode=self.server.mode
        try:
            s.sendall(b"RFB 003.008\n");assert exact(s,12)==b"RFB 003.008\n"
            s.sendall(b"\x01\x01" if mode=="none" else b"\x02\x01\x02")
            choice=exact(s,1);assert choice==(b"\x01" if mode=="none" else b"\x02")
            if mode!="none":
                s.sendall(bytes(range(16)));assert exact(s,16).hex()=="ee22539f33a5983ec12f9c2edbc995dd"
            if mode=="reject":
                s.sendall(struct.pack("!I",1)+struct.pack("!I",6)+b"denied");self.server.success=True;return
            s.sendall(b"\0\0\0\0");assert exact(s,1)==b"\x01" # shared
            fmt=bytes([32,24,0,1,0,255,0,255,0,255,16,8,0,0,0,0])
            name=b"Owned synthetic RFB";s.sendall(struct.pack("!HH",3,2)+fmt+struct.pack("!I",len(name))+name)
            assert exact(s,20)==b"\0\0\0\0"+fmt
            assert exact(s,16)==b"\x02\0\0\x03"+struct.pack("!iii",0,1,-223)
            assert exact(s,10)==b"\x03\0"+struct.pack("!4H",0,0,3,2)
            raw=bytes([1,2,3,0,4,5,6,0,7,8,9,0,10,11,12,0])
            s.sendall(update(rect(0,0,2,2,0,raw),rect(2,0,1,2,1,struct.pack("!HH",0,0))))
            got=[];requests=0
            while len(got)<4:
                k=exact(s,1)
                if k==b"\x03":exact(s,9);requests+=1
                elif k==b"\x05":got.append(k+exact(s,5))
                elif k==b"\x04":got.append(k+exact(s,7))
                else:raise AssertionError(k)
            assert got==[b"\x05\x01\0\x01\0\x01",b"\x05\0\0\x01\0\x01",b"\x04\x01\0\0\0\0\xff\x0d",b"\x04\0\0\0\0\0\xff\x0d"],got
            if not requests:assert exact(s,10)[0]==3
            s.sendall(update(rect(0,0,2,2,-223)))
            assert exact(s,10)==b"\x03\0"+struct.pack("!4H",0,0,2,2)
            s.sendall(update(rect(0,0,2,2,0,bytes([44,55,66,0])*4)))
            self.server.success=True
        except Exception as e:self.server.error=e;raise
class Server(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True
for mode in ("none","auth","reject"):
    with Server(("127.0.0.1",0),Fixture) as server:
        server.mode=mode;server.success=False;server.error=None;t=threading.Thread(target=server.serve_forever);t.start()
        try:subprocess.run([sys.argv[1],str(server.server_address[1]),mode],check=True,timeout=45)
        finally:server.shutdown();t.join()
        assert server.success and server.error is None,(mode,server.error)
print("PASS actual local RFB None/VNC auth, rejection, framebuffer, controls and resize")
