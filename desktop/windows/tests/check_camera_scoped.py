"""Mandatory independent loopback RTSP/H264 actual decode, no camera/audio device."""
import base64, pathlib, socket, subprocess, sys, tempfile, threading, time
from check_rtsp import SPS,PPS,REALM,NONCE,PASSWORD,digest,read_request,packets,response

test=pathlib.Path(sys.argv[1]).resolve()

def run(mode, markers):
    requests,authorized,accepted,errors=[],[],[],[]
    with socket.socket() as listener:
        listener.bind(("127.0.0.1",0));listener.listen(2);listener.settimeout(15)
        port=listener.getsockname()[1];origin=f"rtsp://127.0.0.1:{port}"
        def server():
            try:
                raw,peer=listener.accept();assert peer[0]=="127.0.0.1";accepted.append(peer[1])
                with raw,raw.makefile("rb",buffering=0) as f:
                    raw.settimeout(15);seq=0;nc=0
                    while True:
                        req=read_request(f)
                        if req is None:break
                        method,uri,h=req;seq+=1;assert int(h["cseq"])==seq and PASSWORD not in str(h);requests.append(method)
                        auth=h.get("authorization","")
                        if mode=="digest" and seq==1:
                            assert not auth and method=="OPTIONS" and uri==origin+"/live"
                            response(raw,seq,401,{"WWW-Authenticate":f'Digest realm="{REALM}", nonce="{NONCE}", algorithm=SHA-256, qop="auth"'});continue
                        if mode=="digest":
                            nc+=1;assert digest(auth,method,uri,nc);authorized.append(method)
                        else:assert not auth
                        if method=="OPTIONS":
                            assert uri==origin+"/live";response(raw,seq)
                        elif method=="DESCRIBE":
                            assert uri==origin+"/live" and h.get("accept")=="application/sdp"
                            sdp=("v=0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1;sprop-parameter-sets="+base64.b64encode(SPS).decode()+","+base64.b64encode(PPS).decode()+"\r\na=control:trackID=1\r\n").encode()
                            response(raw,seq,extra={"Content-Type":"application/sdp","Content-Base":origin+"/live/"},body=sdp)
                        elif method=="SETUP":
                            assert uri==origin+"/live/trackID=1" and h.get("transport")=="RTP/AVP/TCP;unicast;interleaved=0-1" and "session" not in h
                            response(raw,seq,extra={"Transport":"RTP/AVP/TCP;unicast;interleaved=0-1","Session":"owned-camera;timeout=60"})
                        elif method=="PLAY":
                            assert uri==origin+"/live/" and h.get("session")=="owned-camera"
                            response(raw,seq,extra={"Session":"owned-camera"})
                            for i,packet in enumerate(packets(2)):
                                raw.sendall(packet[:3]);raw.sendall(packet[3:])
                                time.sleep(.008)
                                if i%3==2:time.sleep(.04)
                            (markers/"sent").touch()
                        else:raise AssertionError(f"unexpected {method}")
            except BaseException as e:errors.append(repr(e))
        if mode!="preflight":
            thread=threading.Thread(target=server);thread.start()
        try:
            r=subprocess.run([str(test),str(port),mode,str(markers)],capture_output=True,text=True,timeout=35)
            print(r.stdout.strip(),r.stderr.strip(),flush=True)
            assert r.returncode==0,(mode,r.returncode,r.stderr)
        finally:
            if mode!="preflight":thread.join(16);assert not thread.is_alive(),"owned camera server timeout"
        assert not errors,(mode,errors,requests)
        listener.settimeout(.3)
        try:extra,_=listener.accept()
        except socket.timeout:pass
        else:extra.close();raise AssertionError("extra connection")
        if mode=="preflight":assert not accepted and not requests and not authorized
        else:
            assert len(accepted)==1 and f"source port={accepted[0]}" in r.stdout
            expected=["OPTIONS","OPTIONS","DESCRIBE","SETUP","PLAY"] if mode=="digest" else ["OPTIONS","DESCRIBE","SETUP","PLAY"]
            assert requests==expected and authorized==(expected[1:] if mode=="digest" else []),(mode,requests,authorized)
        print("PASS independent scoped player",mode,"connections",len(accepted),"requests",requests,"digest",authorized,"exact EOF/no TEARDOWN",flush=True)

with tempfile.TemporaryDirectory(prefix="contour-scoped-player-") as root:
    for mode in ("preflight","none","digest","owner-revoke"):
        markers=pathlib.Path(root)/mode;markers.mkdir();run(mode,markers)
print("PASS mandatory native scoped H264 playback, red/blue, duplicate/owner revoke/no extra wire")
