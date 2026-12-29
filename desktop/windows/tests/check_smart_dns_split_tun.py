import json
"""Disposable full Wintun: two owned DoH zones, common DNS and selected media route.
DNS travels via the real TUN peer; loopback TLS data is a separate owned check,
not a claim of Internet or physical Windows 10 behavior. No public fixture targets.
"""
import base64, ctypes, hashlib, http.server, ipaddress, os, pathlib, queue
import random, shutil, socket, socketserver, ssl, struct, subprocess, sys
import tempfile, threading, uuid, urllib.parse, time

if os.name != "nt" or os.environ.get("GITHUB_ACTIONS") != "true" or os.environ.get("RUNNER_ENVIRONMENT") != "github-hosted" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable hosted elevated Windows CI")
    sys.exit(77)

core, client, supervisor = [pathlib.Path(x).resolve() for x in sys.argv[1:4]]
system_loss = len(sys.argv)==5 and sys.argv[4]=="--system-dns-loss"
system_dns = len(sys.argv)==5 and sys.argv[4] in ("--system-dns","--system-dns-loss")
combined = len(sys.argv)==6 and sys.argv[4]=="--combined"
custom = len(sys.argv)==5 and sys.argv[4]=="--custom-dns"
traffic = len(sys.argv)==5 and sys.argv[4]=="--traffic"
secure_loss = len(sys.argv)==5 and sys.argv[4]=="--secure-loss"
secure = len(sys.argv)==5 and sys.argv[4] in ("--secure","--secure-loss")
if len(sys.argv)!=4 and not combined and not secure and not custom and not traffic and not system_dns: raise RuntimeError("Unexpected fixture command")
dpi_module = pathlib.Path(sys.argv[5]).resolve() if combined else None
if combined: assert hashlib.sha256(dpi_module.read_bytes()).hexdigest()=="eb53ceeeb981cc6735ac24bb1e51e725280b86630e80fdf19ddc4ee4a5b54ef4", "Pinned ByeDPI mismatch"
openssl = shutil.which("openssl")
if not openssl:
    fallback = pathlib.Path(r"C:\Program Files\Git\usr\bin\openssl.exe")
    if fallback.is_file():
        openssl = str(fallback)
if not openssl:
    raise RuntimeError("OpenSSL fixture certificate tool unavailable")

MEDIA_IP = "198.18.100.2"
MEDIA_PORT = 18081
PEER = "198.18.0.2"
DNS_SUFFIXES = ("alpha.contour.test", "beta.contour.test", "ordinary.contour.test")
A_MARKERS = ("198.51.100.41", "203.0.113.42", "192.0.2.43")
AAAA_MARKERS = ("2001:db8::41", "2001:db8::42", "2001:db8::43")
DNS_PATHS = ("/alpha", "/beta", "/common")

def exact(stream, n):
    data = b""
    while len(data) < n:
        block = stream.recv(n - len(data))
        if not block:
            raise OSError("closed before complete response")
        data += block
    return data

def question(raw):
    if len(raw) < 17 or struct.unpack_from("!H", raw, 4)[0] != 1:
        raise ValueError("One DNS question required")
    p, parts = 12, []
    while True:
        n = raw[p]
        p += 1
        if n == 0:
            break
        if n > 63 or p + n > len(raw):
            raise ValueError("Invalid DNS label")
        parts.append(raw[p:p+n].decode("ascii").lower())
        p += n
    typ, cls = struct.unpack_from("!HH", raw, p)
    if cls != 1:
        raise ValueError("Invalid DNS class")
    return ".".join(parts), typ, p + 4

def dns_reply(raw, host, typ, end, index):
    address = None
    rcode = 0
    expected = host == DNS_SUFFIXES[index] or host.endswith("." + DNS_SUFFIXES[index])
    if index == 2 and host == "media.contour.test":
        address = MEDIA_IP if typ == 1 else None
    elif combined and index == 2 and host in ("dpi.contour.test","server.contour.test"):
        address = ("198.18.100.2" if host=="dpi.contour.test" else "198.18.100.3") if typ == 1 else None
    elif expected and host.startswith("negative-"):
        rcode = 3
    elif expected and host.startswith("live-"):
        address = "127.0.0.1" if typ == 1 else None
    elif expected:
        address = A_MARKERS[index] if typ == 1 else AAAA_MARKERS[index] if typ == 28 else None
    else:
        rcode = 3
    packet = raw[:2] + struct.pack("!5H", 0x8180 | rcode, 1, int(address is not None), 0, 0) + raw[12:end]
    if address:
        ip = ipaddress.ip_address(address).packed
        packet += b"\xc0\x0c" + struct.pack("!HHIH", typ, 1, 0, len(ip)) + ip
    return packet

class RouteAnswers:
    def __init__(self,index,lock,calls):self.index=index;self.lock=lock;self.calls=calls;self.drop=False
    def reply(self,raw):
        name,typ,end=question(raw);assert typ in (1,28) and (name==DNS_SUFFIXES[self.index] or name.endswith("."+DNS_SUFFIXES[self.index])),(self.index,name,typ)
        with self.lock:self.calls.append((self.index,name,typ));drop=self.drop
        if drop:raise OSError("Owned selected resolver deliberately omitted response")
        return dns_reply(raw,name,typ,end,self.index)

class OwnedHttps(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *_):
        pass
    def reply(self, status, mime, body):
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if body:
            self.wfile.write(body)
    def doh(self, raw, path):
        try:
            idx = DNS_PATHS.index(path)
            name, typ, end = question(raw)
            with self.server.lock:
                self.server.dns_calls.append((idx, name, typ))
            self.reply(200, "application/dns-message", dns_reply(raw, name, typ, end, idx))
        except (ValueError, UnicodeError, IndexError, struct.error):
            self.reply(400, "text/plain", b"invalid fixture DNS")
    def do_POST(self):
        path = urllib.parse.urlsplit(self.path).path
        size = int(self.headers.get("Content-Length", "0"))
        if path not in DNS_PATHS or not 0 < size <= 4096:
            return self.reply(400, "text/plain", b"invalid fixture request")
        self.doh(self.rfile.read(size), path)
    def do_GET(self):
        parsed = urllib.parse.urlsplit(self.path)
        if parsed.path in DNS_PATHS:
            try:
                token = urllib.parse.parse_qs(parsed.query)["dns"][0]
                raw = base64.urlsafe_b64decode(token + "=" * (-len(token) % 4))
            except (ValueError, KeyError, IndexError):
                return self.reply(400, "text/plain", b"invalid DNS encoding")
            return self.doh(raw, parsed.path)
        if parsed.path == "/ordinary-control" and system_dns:
            with self.server.lock:self.server.ordinary_control_calls+=1;count=self.server.ordinary_control_calls
            return self.reply(503 if system_loss and count>1 else 200,"text/plain",b"owned independent ordinary control")
        if parsed.path == "/owned-target":
            name = self.headers.get("Host", "").split(":", 1)[0].lower()
            with self.server.lock:
                self.server.tls_calls.append(name)
            return self.reply(200, "text/plain", ("owned-" + name).encode("ascii"))
        self.reply(404, "text/plain", b"not found")

class OwnedH2Dns(socketserver.BaseRequestHandler):
    """The pinned Xray DoH client negotiates HTTP/2; an HTTP/1.1 listener
    would return SERVFAIL from the real tunnel path before any DNS parsing."""
    def handle(self):
        from h2.connection import H2Connection
        from h2.config import H2Configuration
        from h2.events import RequestReceived, DataReceived, StreamEnded
        from h2.exceptions import ProtocolError
        sock = self.request
        sock.settimeout(8)
        if sock.selected_alpn_protocol() != "h2":
            return
        conn = H2Connection(config=H2Configuration(client_side=False, header_encoding="utf-8"))
        pending = {}
        try:
            conn.initiate_connection()
            sock.sendall(conn.data_to_send())
            while True:
                raw = sock.recv(16384)
                if not raw:
                    return
                for event in conn.receive_data(raw):
                    if isinstance(event, RequestReceived):
                        if len(pending) >= 32:
                            return
                        pending[event.stream_id] = (dict(event.headers), bytearray())
                    elif isinstance(event, DataReceived):
                        if event.stream_id not in pending:
                            return
                        headers, body = pending[event.stream_id]
                        body.extend(event.data)
                        if len(body) > 4096:
                            return
                        conn.acknowledge_received_data(event.flow_controlled_length, event.stream_id)
                    elif isinstance(event, StreamEnded):
                        headers, body = pending.pop(event.stream_id)
                        path = headers.get(":path", "")
                        if headers.get(":method") != "POST" or path not in DNS_PATHS or headers.get("content-type", "").split(";")[0] != "application/dns-message":
                            conn.send_headers(event.stream_id, [(":status","400"),("content-length","0")], end_stream=True)
                            continue
                        try:
                            idx = DNS_PATHS.index(path)
                            name, typ, end = question(body)
                            reply = dns_reply(body, name, typ, end, idx)
                            with self.server.lock:
                                self.server.dns_calls.append((idx, name, typ));self.server.h2_calls.append((idx,name,typ))
                            if custom and idx==0 and name.startswith("withheld-"):
                                conn.send_headers(event.stream_id, [(":status","503"),("content-length","0")],end_stream=True);continue
                            conn.send_headers(event.stream_id, [(":status","200"),("content-type","application/dns-message"),("content-length",str(len(reply)))])
                            conn.send_data(event.stream_id, reply, end_stream=True)
                        except (ValueError, UnicodeError, IndexError, struct.error):
                            conn.send_headers(event.stream_id,[(":status","400"),("content-length","0")],end_stream=True)
                data = conn.data_to_send()
                if data:
                    sock.sendall(data)
        except (OSError, KeyError, ProtocolError):
            pass

class MediaSocks(socketserver.BaseRequestHandler):
    def handle(self):
        s = self.request
        s.settimeout(5)
        try:
            if exact(s, 1) != b"\x05" or 0 not in exact(s, exact(s, 1)[0]):
                return
            s.sendall(b"\x05\x00")
            version, command, zero, kind = exact(s, 4)
            if kind == 1:
                host = socket.inet_ntoa(exact(s, 4))
            elif kind == 3:
                host = exact(s, exact(s, 1)[0]).decode("ascii")
            else:
                return
            port = int.from_bytes(exact(s, 2), "big")
            if version != 5 or command != 1 or zero or host not in (MEDIA_IP, "media.contour.test") or port != MEDIA_PORT:
                return
            s.sendall(b"\x05\x00\x00\x01" + b"\x00" * 6)
            request = b""
            while b"\r\n\r\n" not in request and len(request) < 8192:
                request += exact(s, 1)
            if b"Host: media.contour.test\r\n" not in request:
                return
            self.server.calls += 1
            body = b"contour-tun-owned-fixture"
            s.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: " + str(len(body)).encode() + b"\r\nConnection: close\r\n\r\n" + body)
        except (OSError, UnicodeError):
            pass

class OwnedSocks(socketserver.ThreadingTCPServer):
    daemon_threads = True

class OwnedOrdinaryUdp(socketserver.BaseRequestHandler):
    def handle(self):
        raw,sock=self.request
        try:
            name,typ,end=question(raw)
            with self.server.lock:self.server.dns_calls.append((2,name,typ));self.server.udp_calls.append((name,typ))
            sock.sendto(dns_reply(raw,name,typ,end,2),self.client_address)
        except (ValueError,UnicodeError,struct.error,OSError):pass

def query_dns(name, typ, negative=False):
    ident = random.randint(1, 65535)
    raw = struct.pack("!6H", ident, 0x0100, 1, 0, 0, 0) + b"".join(bytes([len(x)]) + x.encode() for x in name.split(".")) + b"\x00" + struct.pack("!HH", typ, 1)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.settimeout(8)
        sock.connect((PEER, 53))
        sock.send(raw)
        reply = sock.recv(65535)
    rid, flags, qd, an, _, _ = struct.unpack_from("!6H", reply)
    assert rid == ident and flags & 0x8000 and qd == 1 and not flags & 0x0200, (name, rid, flags, qd, an)
    if negative:
        assert an == 0, ("Unexpected fallback answer for negative specific zone", name, an)
        return None
    assert flags & 15 == 0 and an > 0, (name, flags, an)
    _, _, p = question(reply)
    for _ in range(an):
        while reply[p] and reply[p] & 0xc0 != 0xc0:
            p += 1 + reply[p]
        p += 2 if reply[p] & 0xc0 == 0xc0 else 1
        kind, cls, _, size = struct.unpack_from("!HHIH", reply, p)
        p += 10
        if cls == 1 and kind == typ and size == (4 if typ == 1 else 16):
            return str(ipaddress.ip_address(reply[p:p+size]))
        p += size
    raise AssertionError(("Missing requested answer", name, typ))

def target_tls(host, tls_port, ca, verify_dns=True):
    # Verify actual Windows DNS API lookup as well as explicit TUN peer queries.
    if verify_dns:
        addresses = {row[4][0] for row in socket.getaddrinfo(host, tls_port, socket.AF_INET, socket.SOCK_STREAM)}
        assert addresses == {"127.0.0.1"}, (host, addresses)
    context = ssl.create_default_context(cafile=str(ca))
    # Loopback TLS itself is not a TUN traffic claim. Pin the returned address
    # and authenticate the original name to prove the DNS answer is usable.
    with socket.create_connection(("127.0.0.1", tls_port), timeout=5) as raw:
        with context.wrap_socket(raw, server_hostname=host) as conn:
            conn.settimeout(5)
            conn.sendall(f"GET /owned-target HTTP/1.1\r\nHost: {host}\r\nConnection: close\r\n\r\n".encode())
            response = b""
            while len(response) < 16384:
                part = conn.recv(4096)
                if not part:
                    break
                response += part
    assert b"200 OK" in response and ("owned-" + host).encode() in response, (host, response)

# Combined fixture is test-only. The pinned ByeDPI option --connect-to sets the
# literal loopback address and retains the request port (upstream extend.c).
# No production command accepts this option; no implementation traffic leaves CI.
def owned_free_port():
    with socket.socket(socket.AF_INET,socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1",0));return s.getsockname()[1]
def wait_owned_listener(process,port):
    class Row(ctypes.Structure):
        _fields_=[("state",ctypes.c_uint32),("local_addr",ctypes.c_uint32),("local_port",ctypes.c_uint32),("remote_addr",ctypes.c_uint32),("remote_port",ctypes.c_uint32),("pid",ctypes.c_uint32)]
    table=ctypes.windll.iphlpapi.GetExtendedTcpTable;deadline=__import__("time").monotonic()+12
    while __import__("time").monotonic()<deadline:
        assert process.poll() is None,("Fixture process exited",process.args[0],process.returncode)
        size=ctypes.c_uint32();table(None,ctypes.byref(size),False,socket.AF_INET,3,0)
        if size.value:
            raw=ctypes.create_string_buffer(size.value)
            if table(raw,ctypes.byref(size),False,socket.AF_INET,3,0)==0:
                count=ctypes.c_uint32.from_buffer(raw).value
                for i in range(count):
                    row=Row.from_buffer(raw,4+i*ctypes.sizeof(Row))
                    if row.pid==process.pid and row.local_addr==int.from_bytes(socket.inet_aton("127.0.0.1"),"little") and socket.ntohs(row.local_port&0xffff)==port:return
        __import__("time").sleep(.1)
    raise RuntimeError("PID-bound owned fixture listener not confirmed")
def stop_owned(process):
    if process is not None and process.poll() is None:
        process.terminate()
        try:process.wait(8)
        except subprocess.TimeoutExpired:process.kill();process.wait()
class CombinedHttp(http.server.BaseHTTPRequestHandler):
    def log_message(self,*_):pass
    def do_GET(self):
        host=self.headers.get("Host")
        if self.path!="/fixture" or host not in ("dpi.contour.test","server.contour.test"):
            self.send_error(400);return
        with self.server.lock:self.server.calls.append(host)
        body=b"contour-tun-owned-fixture"
        self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body)

class MetricsSentinel(http.server.BaseHTTPRequestHandler):
    def log_message(self,*_):pass
    def do_GET(self):
        with self.server.lock:self.server.calls+=1
        body=b"owned-metrics-escape-must-not-reach"
        self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body)

with tempfile.TemporaryDirectory(prefix="contour-smart-dns-split-") as tmp:
    root = pathlib.Path(tmp)
    cert, key, der = root/"cert.pem", root/"key.pem", root/"cert.cer"
    subprocess.run([openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", str(key), "-out", str(cert), "-days", "1", "-subj", "/CN=Contour CI Split DNS Fixture", "-addext", "subjectAltName=IP:127.0.0.1,DNS:*.alpha.contour.test,DNS:*.beta.contour.test,DNS:*.ordinary.contour.test", "-addext", "basicConstraints=critical,CA:TRUE", "-addext", "extendedKeyUsage=serverAuth"], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run([openssl, "x509", "-in", str(cert), "-outform", "DER", "-out", str(der)], check=True)
    thumb = hashlib.sha1(der.read_bytes()).hexdigest()
    https = http.server.ThreadingHTTPServer(("127.0.0.1", 0), OwnedHttps)
    https.lock, https.dns_calls, https.tls_calls = threading.Lock(), [], [];https.ordinary_control_calls=0
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(str(cert), str(key))
    https.socket = ctx.wrap_socket(https.socket, server_side=True)
    dns_h2 = OwnedSocks(("127.0.0.1", 0), OwnedH2Dns)
    dns_h2.lock, dns_h2.dns_calls = https.lock, https.dns_calls;dns_h2.h2_calls=[]
    h2ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    h2ctx.load_cert_chain(str(cert), str(key))
    h2ctx.set_alpn_protocols(["h2"])
    dns_h2.socket = h2ctx.wrap_socket(dns_h2.socket, server_side=True)
    media = OwnedSocks(("127.0.0.1", 0), MediaSocks)
    media.calls = 0
    servers=[https,dns_h2,media]
    if system_dns:
        ordinary_udp=socketserver.ThreadingUDPServer(("127.0.0.1",0),OwnedOrdinaryUdp);ordinary_udp.lock=https.lock;ordinary_udp.dns_calls=https.dns_calls;ordinary_udp.udp_calls=[];servers.append(ordinary_udp)
    if traffic:
        sentinel=http.server.ThreadingHTTPServer(('127.0.0.1',0),MetricsSentinel);sentinel.lock=threading.Lock();sentinel.calls=0;servers.append(sentinel)
    dot=None;quic=None;secure_calls=[]
    if secure or custom:
        from secure_dns_fixture import DotServer,Handler,QuicFixture
        dot=DotServer(("127.0.0.1",0),Handler);dot.context=ctx;dot.answers=RouteAnswers(1 if custom else 0,https.lock,secure_calls);servers.append(dot)
        if secure:quic=QuicFixture(cert,key,RouteAnswers(1,https.lock,secure_calls))
    combined_http=None;dpi_proc=None;vless_proc=None;preflight_proc=None;vless_server_log=root/"vless-server.log";preflight_log=root/"vless-preflight.log";user=""
    if combined:
        combined_http=http.server.ThreadingHTTPServer(("127.0.0.1",0),CombinedHttp);combined_http.calls=[];combined_http.lock=threading.Lock();servers.append(combined_http)
    workers = [threading.Thread(target=server.serve_forever, daemon=True) for server in servers]
    for worker in workers:
        worker.start()
    trusted = False
    proc = None
    reader = None
    output = []
    owned_checks_done = False
    try:
        subprocess.run(["certutil", "-f", "-addstore", "Root", str(der)], check=True, timeout=15)
        trusted = True
        if secure:quic.start()
        allowed, denied = root/"selected-browser.exe", root/"other-browser.exe"
        shutil.copy2(client, allowed)
        shutil.copy2(client, denied)
        guid = str(uuid.uuid4())
        log = root/"xray.log"
        base = f"https://127.0.0.1:{dns_h2.server_address[1]}"
        args=[str(supervisor),str(core),"ContourLabFull-"+guid[:8],guid,str(allowed),str(denied),str(media.server_address[1]),base+"/alpha",str(log),"--split",base+"/beta",base+"/common"]
        if system_dns:args[9]="--system-dns-loss" if system_loss else "--system-dns";args.extend([str(ordinary_udp.server_address[1]),f"https://127.0.0.1:{https.server_port}/ordinary-control"])
        if traffic:args[9]="--traffic";args.append(str(sentinel.server_port))
        if secure:args[9]="--secure-split";args.extend([str(dot.server_address[1]),str(quic.port)])
        if custom:args[9]="--custom-split";args[7]=f"https://127.0.0.1:{dns_h2.server_address[1]}/alpha";args.append(str(dot.server_address[1]))
        if combined:
            dpi_port=owned_free_port();vless_port=owned_free_port();user=str(uuid.uuid4());target_port=combined_http.server_port
            while vless_port==dpi_port:vless_port=owned_free_port()
            dpi_proc=subprocess.Popen([str(dpi_module),"--ip","127.0.0.1","--port",str(dpi_port),"--split","1","--connect-to","127.0.0.1"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            wait_owned_listener(dpi_proc,dpi_port)
            with socket.create_connection(("127.0.0.1",dpi_port),3) as sock:
                sock.settimeout(3);sock.sendall(b"\x05\x01\x00");assert exact(sock,2)==b"\x05\x00"
            vless_cfg={"log":{"loglevel":"debug"},"inbounds":[{"tag":"owned-vless","listen":"127.0.0.1","port":vless_port,"protocol":"vless","settings":{"clients":[{"id":user}],"decryption":"none"},"streamSettings":{"network":"tcp","security":"tls","tlsSettings":{"certificates":[{"certificateFile":str(cert),"keyFile":str(key)}]}}}],"outbounds":[{"tag":"deny","protocol":"blackhole"},{"tag":"owned-only","protocol":"freedom","settings":{"redirect":"127.0.0.1:"+str(target_port),"firewall":[{"action":"allow","network":"tcp","ip":["127.0.0.1/32"],"port":str(target_port)},{"action":"block","delay":0,"logLevel":"warning"}]}}],"routing":{"domainStrategy":"AsIs","rules":[{"type":"field","inboundTag":["owned-vless"],"ip":["198.18.100.3"],"port":str(target_port),"outboundTag":"owned-only"},{"type":"field","inboundTag":["owned-vless"],"domain":["full:server.contour.test"],"port":str(target_port),"outboundTag":"owned-only"},{"type":"field","inboundTag":["owned-vless"],"outboundTag":"deny"}]}}
            vless_path=root/"vless-owned.json";vless_path.write_text(json.dumps(vless_cfg),encoding="utf-8")
            with vless_server_log.open("ab") as server_output:
                vless_proc=subprocess.Popen([str(core),"run","-config",str(vless_path)],stdout=server_output,stderr=subprocess.STDOUT)
            wait_owned_listener(vless_proc,vless_port)
            # Verify the owned TLS listener against the actual SAN and generated fixture root before routing.
            with socket.create_connection(("127.0.0.1",vless_port),3) as raw:
                with ssl.create_default_context(cafile=str(cert)).wrap_socket(raw,server_hostname="127.0.0.1") as tls_probe:
                    assert tls_probe.getpeercert(), "Missing owned VLESS TLS certificate"
            # Independent real local Xray VLESS TLS positive before changing any system route.
            # Same strict fixture CA and owned server firewall; exact destination is sent through SOCKS,
            # never contacted directly. Its one receipt is separately recorded before TUN starts.
            preflight_port=owned_free_port()
            preflight_cfg={"log":{"loglevel":"debug"},"inbounds":[{"tag":"owned-control","listen":"127.0.0.1","port":preflight_port,"protocol":"socks","settings":{"auth":"noauth","udp":False}}],"outbounds":[{"tag":"deny","protocol":"blackhole"},{"tag":"owned-vless","protocol":"vless","settings":{"address":"127.0.0.1","port":vless_port,"id":user,"encryption":"none"},"streamSettings":{"network":"tcp","security":"tls","tlsSettings":{"serverName":"127.0.0.1","disableSystemRoot":True,"certificates":[{"certificateFile":str(cert),"usage":"verify"}]}}}],"routing":{"domainStrategy":"AsIs","rules":[{"type":"field","inboundTag":["owned-control"],"ip":["198.18.100.3"],"port":str(target_port),"outboundTag":"owned-vless"},{"type":"field","inboundTag":["owned-control"],"outboundTag":"deny"}]}}
            preflight_path=root/"vless-control.json";preflight_path.write_text(json.dumps(preflight_cfg),encoding="utf-8")
            with preflight_log.open("ab") as control_output:
                preflight_proc=subprocess.Popen([str(core),"run","-config",str(preflight_path)],stdout=control_output,stderr=subprocess.STDOUT)
            wait_owned_listener(preflight_proc,preflight_port)
            with socket.create_connection(("127.0.0.1",preflight_port),3) as raw:
                raw.settimeout(8);raw.sendall(b"\x05\x01\x00");assert exact(raw,2)==b"\x05\x00","Independent local VLESS SOCKS greeting failed"
                raw.sendall(b"\x05\x01\x00\x01"+socket.inet_aton("198.18.100.3")+struct.pack("!H",target_port))
                rep=exact(raw,4);assert rep[:3]==b"\x05\x00\x00",("Independent VLESS SOCKS connection",rep)
                if rep[3]==1:exact(raw,4)
                elif rep[3]==4:exact(raw,16)
                elif rep[3]==3:exact(raw,exact(raw,1)[0])
                else:raise AssertionError("Invalid independent SOCKS reply")
                exact(raw,2);raw.sendall(b"GET /fixture HTTP/1.1\r\nHost: server.contour.test\r\nConnection: close\r\n\r\n")
                reply=b""
                while len(reply)<8192:
                    block=raw.recv(4096)
                    if not block:break
                    reply+=block
                    if b"200 OK" in reply and b"contour-tun-owned-fixture" in reply:break
                assert b"200 OK" in reply and b"contour-tun-owned-fixture" in reply,("Independent real VLESS request failed",reply[:120])
            with combined_http.lock:
                assert combined_http.calls==["server.contour.test"],("Independent VLESS wrong target receipt",combined_http.calls)
                combined_http.calls.clear()
            stop_owned(preflight_proc)
            print("PASS independent actual local VLESS TLS client/server and exact owned loopback firewall before TUN",flush=True)
            args[9]="--combined";args.extend([str(dpi_port),str(vless_port),user])
        proc = subprocess.Popen(args,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding="utf-8",errors="replace",bufsize=1)
        q = queue.Queue()
        def read():
            try:
                for line in proc.stdout:
                    line = line.strip()
                    output.append(line)
                    q.put(line)
            finally:
                q.put(None)
        reader = threading.Thread(target=read, name="smart-dns-split-supervisor-output")
        reader.start()
        if system_loss:
            proc.wait(timeout=55);reader.join(timeout=5);assert proc.returncode==0 and not any(line=="READY" for line in output) and any(line.startswith("SYSTEM_DNS_CONTROL_ROLLBACK ") for line in output),(proc.returncode,output)
            with https.lock:assert https.ordinary_control_calls==2,https.ordinary_control_calls
            owned_checks_done=True
        else:
            while True:
                line = q.get(timeout=55)
                if line is None:
                    raise RuntimeError("Supervisor exited: " + str(output))
                if line == "READY":
                    break
            tag = guid[:8]
            names = [f"probe-{tag}.{zone}" for zone in DNS_SUFFIXES]
            for i, name in enumerate(names):
                assert query_dns(name, 1) == A_MARKERS[i], name
                assert query_dns(name, 28) == AAAA_MARKERS[i], name
            negative = f"negative-{tag}.{DNS_SUFFIXES[0]}"
            query_dns(negative, 1, negative=True)
            if secure or custom:
                negative2=f"negative-{tag}.{DNS_SUFFIXES[1]}";query_dns(negative2,1,negative=True)
            # Actual media route, separate from Smart DNS, through the selected
            # process+Host rule to owned SOCKS; DNS comes from common resolver.
            assert query_dns("media.contour.test", 1) == MEDIA_IP
            result = subprocess.run([str(allowed), MEDIA_IP, str(MEDIA_PORT), "--host", "media.contour.test"], capture_output=True, text=True, timeout=10)
            assert result.returncode == 0 and media.calls == 1, (result.stdout, result.stderr, media.calls)
            result = subprocess.run([str(denied), MEDIA_IP, str(MEDIA_PORT), "--host", "media.contour.test"], capture_output=True, text=True, timeout=10)
            assert result.returncode != 0 and media.calls == 1, "Unselected process reached media gateway"
            if traffic:
                assert "TRAFFIC_PRIVATE authenticated-exact-destination-no-fallback" in output,"Native metrics authentication/destination proof absent"
                with sentinel.lock:assert sentinel.calls==0,"Private metrics request escaped to an owned independent destination"
                def next_traffic(predicate):
                    deadline=time.monotonic()+12
                    while time.monotonic()<deadline:
                        line=q.get(timeout=max(0.1,deadline-time.monotonic()))
                        if line is None:raise RuntimeError("Metrics supervisor exited: "+str(output))
                        if line.startswith("TRAFFIC "):
                            rows=json.loads(line.removeprefix("TRAFFIC "))
                            assert [r["cards"] for r in rows]==[["fixture-dns"],["fixture-media"]],rows
                            media_row=rows[1]
                            if predicate(media_row):return media_row
                    raise RuntimeError("No measured owned traffic: "+str(output[-12:]))
                baseline_traffic=next_traffic(lambda row: isinstance(row["up"],int) and row["up"]>0 and isinstance(row["down"],int) and row["down"]>0)
                result=subprocess.run([str(allowed),MEDIA_IP,str(MEDIA_PORT),"--host","media.contour.test"],capture_output=True,text=True,timeout=10)
                assert result.returncode==0 and media.calls==2,(result.stdout,result.stderr,media.calls)
                observed_traffic=next_traffic(lambda row: isinstance(row["up"],int) and row["up"]>baseline_traffic["up"] and isinstance(row["down"],int) and row["down"]>baseline_traffic["down"] and isinstance(row["up_rate"],int) and row["up_rate"]>0 and isinstance(row["down_rate"],int) and row["down_rate"]>0)
                print("PASS actual private Xray selected-card counters increased after second owned request",baseline_traffic,observed_traffic,flush=True)
                with sentinel.lock:assert sentinel.calls==0,"Private metrics destination unexpectedly reached"
    
            if combined:
                for host,ip in (("dpi.contour.test","198.18.100.2"),("server.contour.test","198.18.100.3")):
                    assert query_dns(host,1)==ip
                    result=subprocess.run([str(allowed),ip,str(combined_http.server_port),"--host",host],capture_output=True,text=True,timeout=10)
                    assert result.returncode==0,(host,result.stdout,result.stderr)
                    result=subprocess.run([str(denied),ip,str(combined_http.server_port),"--host",host],capture_output=True,text=True,timeout=10)
                    assert result.returncode!=0,("Unselected process reached "+host,result.stdout)
                with combined_http.lock:assert combined_http.calls==["dpi.contour.test","server.contour.test"],combined_http.calls
                # Same owned VLESS endpoint/UUID/port and SAN, but an untrusted replacement certificate.
                # Prove actual core refuses the wrong signer rather than silently disabling verification.
                stop_owned(vless_proc)
                bad_cert,bad_key=root/"untrusted.pem",root/"untrusted-key.pem"
                subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(bad_key),"-out",str(bad_cert),"-days","1","-subj","/CN=Contour untrusted CI fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
                vless_cfg["inbounds"][0]["streamSettings"]["tlsSettings"]["certificates"]=[{"certificateFile":str(bad_cert),"keyFile":str(bad_key)}]
                vless_path.write_text(json.dumps(vless_cfg),encoding="utf-8")
                with vless_server_log.open("ab") as server_output:
                    vless_proc=subprocess.Popen([str(core),"run","-config",str(vless_path)],stdout=server_output,stderr=subprocess.STDOUT)
                wait_owned_listener(vless_proc,vless_port)
                with socket.create_connection(("127.0.0.1",vless_port),3) as raw:
                    with ssl.create_default_context(cafile=str(bad_cert)).wrap_socket(raw,server_hostname="127.0.0.1") as tls_probe:
                        assert tls_probe.getpeercert(), "Replacement TLS endpoint did not present certificate"
                result=subprocess.run([str(allowed),"198.18.100.3",str(combined_http.server_port),"--host","server.contour.test"],capture_output=True,text=True,timeout=10)
                assert result.returncode!=0,"Untrusted VLESS server unexpectedly reached the owned target"
                assert "certificate signed by unknown authority" in log.read_text(errors="replace"),"Actual Xray certificate rejection not observed"
                with combined_http.lock:assert combined_http.calls==["dpi.contour.test","server.contour.test"],"Wrong signer forwarded data"
                print("PASS real VLESS trusted fixture CA and actual untrusted signer rejection",flush=True)
                stop_owned(dpi_proc);stop_owned(vless_proc)
                for host,ip in (("dpi.contour.test","198.18.100.2"),("server.contour.test","198.18.100.3")):
                    result=subprocess.run([str(allowed),ip,str(combined_http.server_port),"--host",host],capture_output=True,text=True,timeout=10)
                    assert result.returncode!=0,("Unexpected direct fallback",host,result.stdout)
                with combined_http.lock:assert combined_http.calls==["dpi.contour.test","server.contour.test"],"Stopped gateway forwarded or fell back"
                print("PASS one full TUN, actual pinned ByeDPI loopback-mapped owned HTTP and actual local VLESS server, process/domain isolation, no fallback after exit stop",flush=True)
            live = [f"live-{tag}.{zone}" for zone in DNS_SUFFIXES]
            for host in live:
                target_tls(host, https.server_port, cert)
            if secure:
                # New, uncached names: owned protected servers deliberately withhold responses; common must not answer either.
                for i,answer in enumerate((dot.answers,quic.answers)):
                    failed=f"withheld-{tag}.{DNS_SUFFIXES[i]}"
                    with https.lock:answer.drop=True
                    try:query_dns(failed,1,negative=True)
                    except socket.timeout:pass # fail closed without an answer is allowed only on the deliberate failure
                    finally:
                        with https.lock:answer.drop=False
                    with https.lock:
                        assert {idx for idx,host,_ in secure_calls if host==failed}=={i} and not any(host==failed for _,host,_ in https.dns_calls),"Withheld protected query not observed or leaked"
                assert query_dns(f"independent-{tag}.{DNS_SUFFIXES[2]}",1)==A_MARKERS[2],"Ordinary DNS lost after protected endpoint failures"
            if custom:
                blocked=f"withheld-{tag}.{DNS_SUFFIXES[0]}"
                try:query_dns(blocked,1,negative=True)
                except socket.timeout:pass
                with https.lock:
                    assert {idx for idx,host,_ in https.dns_calls if host==blocked}=={0} and not any(host==blocked for _,host,_ in secure_calls),"Custom DoH HTTP refusal leaked to another resolver"
                assert query_dns(f"independent-{tag}.{DNS_SUFFIXES[2]}",1)==A_MARKERS[2],"Ordinary DNS lost after custom DoH refusal"
            with https.lock:
                calls, tls = list(https.dns_calls), list(https.tls_calls)
                if secure:
                    assert all(idx==2 for idx,_,_ in calls),("Protected DNS leaked to DoH",calls)
                    assert {idx for idx,host,_ in secure_calls if host==negative2}=={1},"DoQ negative did not reach selected server"
                    calls+=list(secure_calls)
                if custom:
                    assert all(idx in (0,2) for idx,_,_ in calls) and all(idx==1 for idx,_,_ in secure_calls),"Custom DNS transport or common resolver overlap"
                    assert {idx for idx,host,_ in secure_calls if host==negative2}=={1},"Custom DoT negative not handled by selected resolver"
                    calls+=list(secure_calls)
            for i, name in enumerate(names):
                for typ in (1, 28):
                    observed = [idx for idx, hostname, kind in calls if hostname == name and kind == typ]
                    assert observed and set(observed) == {i}, (name, typ, observed)
            assert {idx for idx, host, _ in calls if host == negative} == {0}, "Negative specific DNS leaked to common"
            assert {idx for idx, host, _ in calls if host == "media.contour.test"} == {2}, "Media DNS did not use common resolver"
            if combined:
                for host in ("dpi.contour.test","server.contour.test"):
                    assert {idx for idx,name,_ in calls if name==host}=={2},("Combined selected DNS leakage",host)
            for i, host in enumerate(live):
                assert {idx for idx, name, _ in calls if name == host} == {i}, (host, calls)
            assert set(tls) == set(live), tls
            if system_dns:
                with https.lock:
                    udp_observed=set(ordinary_udp.udp_calls);h2_observed=list(dns_h2.h2_calls)
                assert (names[2],1) in udp_observed and (names[2],28) in udp_observed and (live[2],1) in udp_observed and ("media.contour.test",1) in udp_observed,udp_observed
                assert not any(name==negative or name.endswith("."+DNS_SUFFIXES[0]) or name.endswith("."+DNS_SUFFIXES[1]) for name,_ in udp_observed),"Selective zone leaked to ordinary UDP DNS"
                assert not any(idx==2 and (name==names[2] or name==live[2] or name=="media.contour.test") for idx,name,_ in h2_observed),"Ordinary DNS silently used DoH fallback"
                assert https.ordinary_control_calls==2,https.ordinary_control_calls
                print("PASS Auto System DNS runtime ordered numeric UDP peer, actual Wintun A/AAAA and Windows name lookup, ordinary TLS, selective no fallback and direct-default route",flush=True)
            owned_checks_done = True
    except Exception:
        if combined:
            # Preserve bounded, relevant owned-protocol traces even when ambient Windows DNS
            # generates more log output; never print the generated VLESS UUID or private key.
            for trace in (preflight_log,vless_server_log,root/"xray.log"):
                if trace.is_file():
                    lines=trace.read_text(errors="replace").splitlines()
                    relevant=[line.replace(user,"[fixture-credential]") if user else line for line in lines if any(token in line.lower() for token in ("server.contour.test","dpi.contour.test","198.18.100.3","198.18.100.2","vless","certificate","firewall","127.0.0.1:"+str(vless_port if "vless_port" in locals() else 0)))]
                    print("OWNED TRACE "+trace.name,flush=True)
                    print("\n".join(relevant[-100:]),flush=True)
        elif (root/"xray.log").exists():
            print((root/"xray.log").read_text(errors="replace")[-6000:])
        raise
    finally:
        try:
            if proc is not None:
                if proc.poll() is None:
                    try:
                        proc.stdin.write("KILL_DNS\n" if secure_loss and owned_checks_done else "STOP\n")
                        proc.stdin.flush()
                    except OSError:
                        pass
                    try:
                        proc.wait(55)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()
                if reader is not None:
                    reader.join(timeout=10)
                try:
                    proc.stdin.close()
                except OSError as close_error:
                    # An already-exited supervisor can break its stdin; keep the actual primary failure.
                    if proc.poll() is None: raise
                    print("Supervisor stdin already closed:", close_error, flush=True)
                proc.stdout.close()
                print("\n".join(output), flush=True)
                if owned_checks_done and proc.returncode == 0 and ("STOPPED" in output or system_loss):
                    baseline_rows = [line.removeprefix("RECOVERY_BASELINE ") for line in output if line.startswith("RECOVERY_BASELINE ")]
                    stop_rows = [line.removeprefix("RECOVERY_STOP ") for line in output if line.startswith("RECOVERY_STOP ")]
                    assert len(baseline_rows) == len(stop_rows) == 1, "Actual durable baseline/stop receipts missing"
                    native = json.loads(stop_rows[0])
                    if secure or custom:assert native["dns_bridges_exited"] is True,native
                    if secure_loss:assert len([line for line in output if line.startswith("DNS_BRIDGE_LOSS ") and line.endswith(" restored")])==1,"Actual owned DNS bridge loss not observed"
                    assert all(native.get(k) is True for k in ("restored", "core_exited", "adapter_absent", "routes_match", "dns_match", "wfp_match")), native
                    proof = subprocess.run([str(supervisor), "--assess-recovery"], input=baseline_rows[0]+"\n", capture_output=True, text=True, timeout=15)
                    assert proof.returncode == 0, (proof.stdout, proof.stderr)
                    assessed = json.loads(proof.stdout)
                    assert all(assessed.get(k) is True for k in ("confirmed", "host_absent", "route_children_absent", "adapter_absent", "routes_match", "dns_match", "wfp_match")), assessed
                    target_tls("post-rollback.ordinary.contour.test", https.server_port, cert, verify_dns=False)
                    print("PASS actual post-host read-only baseline recovery and owned direct strict TLS", flush=True)
        finally:
            try:
                stop_owned(preflight_proc);stop_owned(dpi_proc);stop_owned(vless_proc)
            finally:
                try:
                    if trusted:subprocess.run(["certutil", "-delstore", "Root", thumb], check=True, timeout=15)
                finally:
                    if quic is not None and hasattr(quic,"thread"):quic.stop()
                    for server, worker in zip(servers, workers):
                        server.shutdown()
                        worker.join(timeout=5)
                        server.server_close()
    if system_dns:assert len([line for line in output if line.startswith("SYSTEM_DNS_BINDING ") and line.endswith(" exact-selected-interface-before-mutation")])==1,"Actual OS egress binding evidence missing"
    if system_loss:
        assert owned_checks_done and proc is not None and proc.returncode==0 and any(line.startswith("SYSTEM_DNS_CONTROL_ROLLBACK ") for line in output),"Owned post-control loss rollback unconfirmed"
        print("PASS actual owned baseline HTTPS success then post-control HTTP503 triggers full native rollback; no READY",flush=True)
        sys.exit(0)
    assert proc is not None and proc.returncode == 0 and "STOPPED" in output, "Full tunnel rollback unconfirmed"
    assert output.count("PHYSICAL_EGRESS stable-exact-owned-guid-exclusion")==1,"Actual physical egress exclusion receipt missing"
    observed = [line.split() for line in output if line.startswith("MONITOR ")]
    assert len(observed) == 1 and len(observed[0]) == 6, "Actual Wintun aggregate monitor evidence missing"
    before_rx, before_tx, after_rx, after_tx, rate_points = map(int, observed[0][1:])
    assert after_rx >= before_rx and after_tx >= before_tx and after_rx + after_tx > before_rx + before_tx and rate_points >= 2, "No measured post-baseline adapter delta"
    print("PASS actual Wintun monitor observed aggregate delta during owned fixture traffic and preserved stopped totals")
    print("PASS full Wintun separate A/AAAA DNS zones, no negative fallback, Windows DNS + strict loopback TLS, independent media process route, rollback")
    if custom:print("PASS owned custom DoH/DoT scoped bridge under real full TUN, refusal no fallback and baseline rollback")
    if traffic:
        assert output.count("TRAFFIC_CLOSED exact-listener-absent-and-no-snapshot")==1,"Private metrics listener termination missing"
        with sentinel.lock:assert sentinel.calls==0,"Metrics sentinel was contacted"
        print("PASS private authenticated selected-card counters, no destination escape or stale listener, real TUN rollback")
