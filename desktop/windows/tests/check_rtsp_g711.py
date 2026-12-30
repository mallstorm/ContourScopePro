"""Owned loopback G.711 negotiation/demux fixture; no real camera, audio device, file or external host."""
import base64, re, socketserver, struct, subprocess, sys, threading
from check_rtsp import SPS, PPS, IDRS, USER, PASSWORD, REALM, NONCE, digest, read_request, packets
test=sys.argv[1]
ALAW=bytes.fromhex("2a2826320a1a6a7a455d575555d5d5d5d7ddc5faea9a8ab2a6a8aab2d532d5c7")
MULAW=bytes.fromhex("00020c18202f3f4e676f7b7e7efffffefbefe7cebfafa0988c828098ff18ffe4")
def reply(sock,seq,status=200,extra=None,body=b""):
    h=f"RTSP/1.0 {status} "+{200:"OK",401:"Unauthorized",302:"Found"}[status]+f"\r\nCSeq: {seq}\r\n"
    for k,v in (extra or {}).items():h+=f"{k}: {v}\r\n"
    if body:h+=f"Content-Length: {len(body)}\r\n"
    sock.sendall(h.encode("ascii")+b"\r\n"+body)
def wire(channel,pt,seq,ts,payload,ssrc=22,marker=False):
    b=struct.pack("!BBHII",0x80,pt|(128 if marker else 0),seq&0xffff,ts&0xffffffff,ssrc)+payload
    return b"$"+bytes([channel])+struct.pack("!H",len(b))+b
def send_split(sock,b):
    sock.sendall(b[:3]);sock.sendall(b[3:])
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        srv=self.server;mode=srv.mode
        with srv.guard:srv.connections+=1
        self.request.settimeout(15);f=self.request.makefile("rb")
        seq=nc=0;cnonce=None;video_setup=audio_setup=False
        try:
            while True:
                req=read_request(f)
                if req is None:break
                method,uri,h=req;seq+=1
                assert int(h["cseq"])==seq and PASSWORD not in str(h)
                srv.requests.append((method,uri))
                auth=h.get("authorization","")
                if not auth:
                    assert method=="OPTIONS" and seq==1 and "session" not in h
                    reply(self.request,seq,401,{"WWW-Authenticate":f'Digest realm="{REALM}", nonce="{NONCE}", algorithm=SHA-256, qop="auth"'})
                    continue
                nc+=1;assert digest(auth,method,uri,nc)
                actual_nonce=re.search(r'cnonce="([^"]+)"',auth).group(1)
                if cnonce is None:cnonce=actual_nonce
                assert actual_nonce==cnonce
                srv.authorized.append(method)
                origin=srv.origin
                if method=="OPTIONS":
                    assert uri==origin+"/live" and "session" not in h
                    reply(self.request,seq,extra={"Public":"OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN"})
                elif method=="DESCRIBE":
                    assert uri==origin+"/live" and h.get("accept")=="application/sdp" and "session" not in h
                    control="rtsp://127.0.0.2:554/live" if mode=="audio-foreign" else "trackID=2"
                    # PCMA static PT8; PCMU dynamic PT97 exact 8k/mono.
                    sdp=("v=0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1;sprop-parameter-sets="+base64.b64encode(SPS).decode()+","+base64.b64encode(PPS).decode()+"\r\na=control:trackID=1\r\n"
                         "m=audio 0 RTP/AVP 8 97\r\na=rtpmap:97 PCMU/8000/1\r\na=control:"+control+"\r\n")
                    if mode=="audio-ambiguous":sdp+="m=audio 0 RTP/AVP 8\r\na=control:trackID=3\r\n"
                    reply(self.request,seq,extra={"Content-Type":"application/sdp","Content-Base":origin+"/live/"},body=sdp.encode("ascii"))
                elif method=="SETUP":
                    if not video_setup:
                        assert uri==origin+"/live/trackID=1" and "session" not in h
                        assert h.get("transport")=="RTP/AVP/TCP;unicast;interleaved=0-1";video_setup=True
                        reply(self.request,seq,extra={"Transport":"RTP/AVP/TCP;unicast;interleaved=0-1;ssrc=00000007","Session":"owned-session;timeout=60"})
                    else:
                        assert not audio_setup and mode!="audio-default" and uri==origin+"/live/trackID=2"
                        assert h.get("session")=="owned-session" and h.get("transport")=="RTP/AVP/TCP;unicast;interleaved=2-3";audio_setup=True
                        extra={"Transport":"RTP/AVP/TCP;unicast;interleaved=2-3;ssrc=00000016","Session":"owned-session;timeout=60"}
                        if mode=="audio-session":extra["Session"]="foreign-session"
                        if mode=="audio-missing-session":del extra["Session"]
                        if mode=="audio-transport":extra["Transport"]="RTP/AVP/TCP;unicast;interleaved=0-1"
                        if mode=="audio-foreign-transport":extra["Transport"]+=";destination=127.0.0.2"
                        if mode=="audio-redirect":
                            reply(self.request,seq,302,{"Location":"rtsp://127.0.0.2:554/foreign"});continue
                        if mode=="audio-rechallenge":
                            reply(self.request,seq,401,{"WWW-Authenticate":f'Digest realm="different", nonce="different", algorithm=SHA-256, qop="auth"'});continue
                        reply(self.request,seq+1 if mode=="audio-cseq" else seq,extra=extra)
                elif method=="PLAY":
                    assert uri==origin+"/live/" and h.get("session")=="owned-session"
                    assert video_setup and (audio_setup or mode=="audio-default")
                    assert mode in ("audio-pcma","audio-pcmu","audio-gap","audio-stop","audio-overflow","audio-reset","audio-default","audio-play-session","audio-play-missing-session","audio-play-rechallenge")
                    if mode=="audio-play-session":
                        reply(self.request,seq,extra={"Session":"foreign-session"});continue
                    if mode=="audio-play-missing-session":
                        reply(self.request,seq);continue
                    if mode=="audio-play-rechallenge":
                        reply(self.request,seq,401,{"WWW-Authenticate":f'Digest realm="different", nonce="different", algorithm=SHA-256, qop="auth"'});continue
                    reply(self.request,seq,extra={"Session":"owned-session"})
                    pt=97 if mode=="audio-pcmu" else 8;wave=MULAW if pt==97 else ALAW
                    # Wrong announced SSRC/PT ahead of the real first packet must not bind.
                    send_split(self.request,wire(2,pt,65535,0xfffffff0,wave,99,True))
                    send_split(self.request,wire(2,127,65535,0xfffffff0,wave,22,True))
                    if mode=="audio-overflow":
                        for i in range(9):send_split(self.request,wire(2,pt,1+i,1000+i*len(wave),wave))
                        continue
                    if mode=="audio-reset":
                        send_split(self.request,wire(2,pt,1,1000,wave));send_split(self.request,wire(2,pt,2,999,wave));continue
                    seqs=[65535,0,1,2];times=[0xfffffff0,(0xfffffff0+len(wave))&0xffffffff,(0xfffffff0+2*len(wave))&0xffffffff,(0xfffffff0+3*len(wave))&0xffffffff]
                    if mode=="audio-gap":
                        seqs=[65535,1,2,3];times[1:]=[(x+64)&0xffffffff for x in times[1:]]
                    vp=list(packets())
                    for i in range(1 if mode=="audio-stop" else 4):
                        send_split(self.request,wire(2,pt,seqs[i],times[i],wave,22,i==0))
                        if mode=="audio-stop":send_split(self.request,wire(2,pt,0,times[1],wave,22))
                        # RTCP channels 1 and 3 are ignored. Cross-channel PTs rejected.
                        send_split(self.request,b"$\x01\x00\x08\x80\xc8\x00\x01\x00\x00\x00\x07")
                        send_split(self.request,b"$\x03\x00\x08\x80\xc8\x00\x01\x00\x00\x00\x16")
                        send_split(self.request,wire(0,pt,seqs[i],times[i],wave,22))
                        send_split(self.request,wire(2,96,seqs[i],times[i],IDRS[i],7))
                        for raw in vp[3*i:3*i+3]:send_split(self.request,raw)
                elif method=="TEARDOWN":
                    assert uri==origin+"/live/" and h.get("session")=="owned-session" and video_setup
                    return
                else:raise AssertionError("unexpected method "+method)
        except (ConnectionResetError,BrokenPipeError):pass
        except BaseException as e:srv.errors.append(repr(e))
        finally:f.close();srv.done.set()
class Server(socketserver.ThreadingTCPServer):daemon_threads=False;allow_reuse_address=True
modes=["audio-pcma","audio-pcmu","audio-gap","audio-stop","audio-overflow","audio-reset","audio-default",
       "audio-session","audio-missing-session","audio-transport","audio-foreign-transport","audio-redirect","audio-rechallenge","audio-cseq","audio-foreign","audio-ambiguous",
       "audio-play-session","audio-play-missing-session","audio-play-rechallenge","audio-ownerless"]
for mode in modes:
    with Server(("127.0.0.1",0),Handler) as server:
        server.origin=f"rtsp://127.0.0.1:{server.server_address[1]}";server.mode=mode;server.requests=[];server.authorized=[];server.errors=[];server.connections=0;server.guard=threading.Lock();server.done=threading.Event()
        listener=threading.Thread(target=server.serve_forever);listener.start()
        try:r=subprocess.run([test,server.origin+"/live",mode],timeout=25)
        finally:server.shutdown();listener.join()
        if mode!="audio-ownerless":assert server.done.wait(5),(mode,"owned connection did not close")
        assert r.returncode==0,(mode,r.returncode)
        assert not server.errors,(mode,server.errors)
        origin=server.origin
        setup1=("SETUP",origin+"/live/trackID=1");setup2=("SETUP",origin+"/live/trackID=2")
        base=[("OPTIONS",origin+"/live"),("OPTIONS",origin+"/live"),("DESCRIBE",origin+"/live")]
        teardown=("TEARDOWN",origin+"/live/");play=("PLAY",origin+"/live/")
        if mode=="audio-ownerless":expected=[]
        elif mode in ("audio-foreign","audio-ambiguous"):expected=base
        elif mode in ("audio-session","audio-missing-session","audio-transport","audio-foreign-transport","audio-redirect","audio-rechallenge","audio-cseq"):expected=base+[setup1,setup2,teardown]
        elif mode=="audio-default":expected=base+[setup1,play,teardown]
        else:expected=base+[setup1,setup2,play,teardown]
        expected_connections=0 if mode=="audio-ownerless" else 1
        assert server.connections==expected_connections and server.requests==expected and server.authorized==[m for m,_ in expected[1:]],(mode,server.connections,server.requests,server.authorized)
        print(f"PASS owned actual RTSP {mode}: connections={server.connections}, exact CSeq/Digest/Session and requests={[m for m,_ in expected]}",flush=True)
