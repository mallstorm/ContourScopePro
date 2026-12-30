"""Owned loopback RTSP fixture. Four real synthetic 64x48 baseline H264 IDR pictures:
two red and two blue solid-color frames, generated with ffmpeg libx264.
No external camera, no audio, no actual user device.
"""
import base64,hashlib,pathlib,re,socketserver,struct,subprocess,sys,threading,time
SPS=bytes.fromhex("6742c00adc47b0110000030001000003000a8f122780")
PPS=bytes.fromhex("68ce0fc8")
IDRS=[bytes.fromhex(x) for x in (
"6588843a118a000218f1c00040f63800087949c9c9d75d75d75d75e0",
"658882013a118a0002b7f1c00048e638000b6b49c9c9d75d75d75d75e0",
"65888404e84628000d5fc700016d68e00021f32727275d75d75d75d780",
"658882013a118a000357f1c0005b5a3800087cc9c9c9d75d75d75d75e0")]
USER="fixture-user";PASSWORD="fixture-pass";REALM="owned-camera";NONCE="fixed-fixture-nonce"
def digest(header,method,uri,nc):
    if not header.startswith("Digest "):return False
    pairs={m.group(1):m.group(2) if m.group(2) is not None else m.group(3) for m in re.finditer(r'([a-zA-Z0-9_-]+)=(?:"([^"]*)"|([^,\s]+))',header[7:])}
    c=pairs.get("cnonce","");assert len(c)==32
    if any(pairs.get(k)!=v for k,v in {"username":USER,"realm":REALM,"nonce":NONCE,"uri":uri,"algorithm":"SHA-256","qop":"auth","nc":f"{nc:08x}"}.items()):return False
    h=lambda x:hashlib.sha256(x.encode()).hexdigest()
    return pairs.get("response")==h(f"{h(USER+':'+REALM+':'+PASSWORD)}:{NONCE}:{nc:08x}:{c}:auth:{h(method+':'+uri)}")
def read_request(file):
    line=file.readline(8193)
    if not line:return None
    assert len(line)<=8192 and line.endswith(b"\r\n");method,uri,version=line.decode("ascii").strip().split(" ")
    assert version=="RTSP/1.0"
    headers={}
    while True:
        line=file.readline(8193);assert line and len(line)<=8192
        if line==b"\r\n":break
        k,v=line.decode("ascii").split(":",1);k=k.lower();assert k not in headers;headers[k]=v.strip()
    assert "content-length" not in headers or headers["content-length"]=="0"
    return method,uri,headers
def response(sock,cseq,status=200,extra={},body=b""):
    reason={200:"OK",401:"Unauthorized"}[status]
    h=f"RTSP/1.0 {status} {reason}\r\nCSeq: {cseq}\r\n"
    for k,v in extra.items():h+=f"{k}: {v}\r\n"
    if body:h+=f"Content-Length: {len(body)}\r\n"
    sock.sendall(h.encode()+b"\r\n"+body)
def packets(repeat=1):
    seq=65534
    def frame(payload,ts,marker):
        nonlocal seq
        b=struct.pack("!BBHII",0x80,96|(128 if marker else 0),seq,ts,7)+payload;seq=(seq+1)&0xffff
        return b"$\x00"+struct.pack("!H",len(b))+b
    for i,idr in enumerate(IDRS*repeat):
        ts=90000+i*18000
        # STAP-A parameter sets and FU-A split IDR. One real complete picture per marker.
        stap=b"\x78"+struct.pack("!H",len(SPS))+SPS+struct.pack("!H",len(PPS))+PPS
        mid=len(idr)//2
        yield frame(stap,ts,False)
        yield frame(b"\x7c\x85"+idr[1:mid],ts,False)
        yield frame(b"\x7c\x45"+idr[mid:],ts,True)
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        with self.server.guard:self.server.connections+=1
        self.request.settimeout(15);f=self.request.makefile("rb");expected_seq=0;nc=0
        try:
            while True:
                req=read_request(f)
                if req is None:break
                method,uri,h=req;expected_seq+=1;assert int(h["cseq"])==expected_seq and PASSWORD not in str(h)
                self.server.requests.append(method)
                auth=h.get("authorization","")
                if not auth:
                    assert method=="OPTIONS" and expected_seq==1
                    response(self.request,expected_seq,401,{"WWW-Authenticate":f'Digest realm="{REALM}", nonce="{NONCE}", algorithm=SHA-256, qop="auth"'})
                    continue
                nc+=1
                if not digest(auth,method,uri,nc):
                    assert self.server.mode=="wrong" and nc==1
                    response(self.request,expected_seq,401,{"WWW-Authenticate":f'Digest realm="{REALM}", nonce="{NONCE}", algorithm=SHA-256, qop="auth"'})
                    return
                self.server.authorized.append(method)
                origin=self.server.origin
                if method=="OPTIONS":
                    assert uri==origin+"/live";response(self.request,expected_seq,extra={"Public":"OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN"})
                elif method=="DESCRIBE":
                    assert uri==origin+"/live" and h.get("accept")=="application/sdp"
                    sdp=("v=0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1;sprop-parameter-sets="+base64.b64encode(SPS).decode()+","+base64.b64encode(PPS).decode()+"\r\na=control:trackID=1\r\n").encode()
                    base="rtsp://127.0.0.2:554/live/" if self.server.mode=="reject" else origin+"/live/"
                    response(self.request,expected_seq,extra={"Content-Type":"application/sdp","Content-Base":base},body=sdp)
                    if self.server.mode=="reject":return
                elif method=="SETUP":
                    assert uri==origin+"/live/trackID=1" and h.get("transport")=="RTP/AVP/TCP;unicast;interleaved=0-1" and "session" not in h
                    response(self.request,expected_seq,extra={"Transport":"RTP/AVP/TCP;unicast;interleaved=0-1;ssrc=00000007","Session":"owned-session;timeout=60"})
                elif method=="PLAY":
                    assert uri==origin+"/live/" and h.get("session")=="owned-session"
                    response(self.request,expected_seq,extra={"Session":"owned-session"})
                    if self.server.mode=="player-lifecycle":
                        # A bounded real four-picture burst is already in the
                        # socket before cancellation; then await original TEARDOWN.
                        self.request.sendall(b"".join(packets()))
                    else:
                        for i,b in enumerate(packets(2 if self.server.mode=="player" else 1)):
                            # Deliberate split of TCP interleaved header and payload.
                            self.request.sendall(b[:3]);self.request.sendall(b[3:]);time.sleep(0.008)
                            # UI-facing state is polled; pace complete actual pictures.
                            if i%3==2 and self.server.mode=="player":time.sleep(0.035)
                elif method=="TEARDOWN":
                    assert uri==origin+"/live/" and h.get("session")=="owned-session";return
                else:raise AssertionError("unexpected method "+method)
        except (ConnectionResetError,BrokenPipeError):pass
        except BaseException as e:self.server.errors.append(repr(e))
        finally:
            f.close()
            with self.server.guard:self.server.closed_connections+=1
class Server(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True
if __name__=="__main__":
    test=pathlib.Path(sys.argv[1]).resolve();test_mode=sys.argv[2]
    for mode in (["wire","reject","wrong"] if test_mode=="wire" else [test_mode]):
        with Server(("127.0.0.1",0),Handler) as server:
            server.origin=f"rtsp://127.0.0.1:{server.server_address[1]}";server.mode=mode;server.requests=[];server.authorized=[];server.errors=[];server.connections=0;server.closed_connections=0;server.guard=threading.Lock()
            listener=threading.Thread(target=server.serve_forever);listener.start()
            try:r=subprocess.run([str(test),server.origin+"/live",mode],timeout=35)
            finally:server.shutdown();listener.join()
            if r.returncode==77:
                assert mode in ("decode","player","player-lifecycle") and not server.requests and server.connections==0
                sys.exit(77)
            assert r.returncode==0,r.returncode;assert not server.errors,server.errors
            expected=["OPTIONS","OPTIONS","DESCRIBE","SETUP","PLAY","TEARDOWN"] if mode in ("wire","decode","player","player-lifecycle") else ["OPTIONS","OPTIONS","DESCRIBE"] if mode=="reject" else ["OPTIONS","OPTIONS"]
            repeat=2 if mode=="player-lifecycle" else 1
            limit=time.monotonic()+5
            while server.closed_connections!=repeat and time.monotonic()<limit:time.sleep(0.01)
            assert server.connections==repeat and server.closed_connections==repeat and server.requests==expected*repeat,(server.connections,server.closed_connections,server.requests)
            assert server.authorized==(expected[1:]*repeat if mode!="wrong" else []),server.authorized
    print("PASS independent owned RTSP "+test_mode+" fixture")
    