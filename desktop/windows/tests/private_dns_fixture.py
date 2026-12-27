"""Shared owned SOCKS5 remote-name and synthetic DNS helpers. No public targets."""
import ipaddress,socket,socketserver,threading,struct,random
NAMES=("contour-route-fixture.onion","contour-route-fixture.i2p")
POOLS=(ipaddress.ip_network("198.19.0.0/16"),ipaddress.ip_network("fd89:434f:4e54:dead::/112"))
PORT=18479
def exact(sock,n):
    data=b""
    while len(data)<n:
        part=sock.recv(n-len(data))
        if not part:raise RuntimeError("Incomplete socket message")
        data+=part
    return data
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        conn=self.request;conn.settimeout(5)
        try:
            hello=exact(conn,2)
            if hello[0]!=5 or 0 not in exact(conn,hello[1]):return
            conn.sendall(b"\x05\x00")
            head=exact(conn,4)
            if head!=b"\x05\x01\x00\x03":return
            name=exact(conn,exact(conn,1)[0]).decode("ascii").lower();port=int.from_bytes(exact(conn,2),"big")
            if name!=self.server.expected or port!=PORT:return
            self.server.count+=1
            conn.sendall(b"\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x00")
            request=b""
            while b"\r\n\r\n" not in request and len(request)<8192:request+=exact(conn,1)
            if b"GET /fixture " not in request:raise RuntimeError("Wrong owned HTTP request")
            body=b"contour-tun-owned-fixture"
            conn.sendall(b"HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body)
        except (OSError,RuntimeError,UnicodeError):return
class Server(socketserver.ThreadingTCPServer):
    daemon_threads=False;allow_reuse_address=True;block_on_close=True
class SocksFixture:
    def __init__(self,name):
        self.server=Server(("127.0.0.1",0),Handler);self.server.expected=name;self.server.count=0
        self.thread=threading.Thread(target=self.server.serve_forever,name="owned-private-socks")
    def __enter__(self):
        self.thread.start();return self.server
    def __exit__(self,*args):
        self.server.shutdown();self.thread.join();self.server.server_close()
def dns_query(server,port,name,qtype):
    ident=random.randint(1,65535)
    q=struct.pack("!6H",ident,0x0100,1,0,0,0)+b"".join(bytes([len(x)])+x.encode("ascii") for x in name.split("."))+b"\0"+struct.pack("!HH",qtype,1)
    family=socket.AF_INET6 if ":" in server else socket.AF_INET
    with socket.socket(family,socket.SOCK_DGRAM) as s:
        s.settimeout(8);s.connect((server,port));s.send(q);r=s.recv(65535)
    assert len(r)>=12,"DNS truncated"
    rid,flags,qd,an,_,_=struct.unpack_from("!6H",r)
    assert rid==ident and flags&0x8000 and not flags&0x0200 and flags&15==0 and qd==1 and an>0,(rid,flags,qd,an)
    def skip(off):
        for _ in range(128):
            n=r[off];off+=1
            if n==0:return off
            if n&0xc0==0xc0:return off+1
            assert n<=63;off+=n
        raise RuntimeError("DNS name limit")
    off=skip(12)+4
    for _ in range(an):
        off=skip(off);typ,cls,ttl,n=struct.unpack_from("!HHIH",r,off);off+=10
        if typ==qtype and cls==1 and n==(4 if qtype==1 else 16):
            ip=ipaddress.ip_address(r[off:off+n]);assert ip in POOLS[0 if qtype==1 else 1],f"Non-synthetic result {ip}";return str(ip)
        off+=n
    raise RuntimeError("No fake address")
def free_port(kind=socket.SOCK_STREAM):
    with socket.socket(socket.AF_INET,kind) as s:s.bind(("127.0.0.1",0));return s.getsockname()[1]
def connect_fixture(port,ip):
    family=socket.AF_INET6 if ":" in ip else socket.AF_INET
    with socket.create_connection(("127.0.0.1",port),timeout=5) as s:
        s.settimeout(8);s.sendall(b"\x05\x01\x00");assert exact(s,2)==b"\x05\x00"
        address=socket.inet_pton(family,ip)
        s.sendall(bytes([5,1,0,4 if family==socket.AF_INET6 else 1])+address+PORT.to_bytes(2,"big"))
        h=exact(s,4);assert h[:2]==b"\x05\x00",h
        n={1:4,4:16}.get(h[3]);assert n is not None;exact(s,n+2)
        s.sendall(b"GET /fixture HTTP/1.1\r\nHost: owned-test\r\nConnection: close\r\n\r\n")
        r=b""
        while b"contour-tun-owned-fixture" not in r:
            d=s.recv(4096)
            if not d:break
            r+=d
        assert b"contour-tun-owned-fixture" in r,r
