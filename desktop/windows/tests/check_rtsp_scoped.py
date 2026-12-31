"""Independent actual loopback H264/RTSP and exact scoped credential/owner fixture."""
import base64, pathlib, socket, subprocess, sys, tempfile, threading, time
from check_rtsp import SPS, PPS, IDRS, USER, PASSWORD, REALM, NONCE, digest, read_request, packets

test = pathlib.Path(sys.argv[1]).resolve()
challenge = f'Digest realm="{REALM}", nonce="{NONCE}", algorithm=SHA-256, qop="auth"'

def send(sock, seq, status=200, headers=None, body=b""):
    reason = {200:"OK", 401:"Unauthorized", 302:"Found"}[status]
    text = f"RTSP/1.0 {status} {reason}\r\nCSeq: {seq}\r\n"
    for k,v in (headers or {}).items():
        text += f"{k}: {v}\r\n"
    if body:
        text += f"Content-Length: {len(body)}\r\n"
    sock.sendall(text.encode("ascii") + b"\r\n" + body)

def wait_marker(path):
    until = time.monotonic() + 6
    while not path.exists():
        assert time.monotonic() < until, f"owned gate timeout {path.name}"
        time.sleep(.005)

def run(mode, markers):
    requests, authorized, errors, accepted = [], [], [], []
    with socket.socket() as listener:
        listener.bind(("127.0.0.1",0));listener.listen(2);listener.settimeout(12)
        port=listener.getsockname()[1];origin=f"rtsp://127.0.0.1:{port}"
        def server():
            try:
                raw, peer=listener.accept()
                assert peer[0]=="127.0.0.1" and peer[1]
                accepted.append(peer[1])
                with raw, raw.makefile("rb", buffering=0) as f:
                    raw.settimeout(10);seq=0;nc=0
                    while True:
                        req=read_request(f)
                        if req is None:break
                        method, url, headers=req;seq+=1
                        assert int(headers["cseq"])==seq and PASSWORD not in str(headers)
                        requests.append(method)
                        auth=headers.get("authorization","")
                        if (mode in ("digest","rechallenge") and seq>1) or (mode=="digest-late" and seq>=4):
                            nc+=1;assert digest(auth,method,url,nc);authorized.append(method)
                        else:
                            assert not auth, f"unexpected credentials in {mode}"
                        assert "session" not in headers if method!="PLAY" else headers.get("session")=="owned-session"
                        if method=="OPTIONS":
                            assert url==origin+"/live"
                            if seq==1 and mode in ("digest","rechallenge","none-challenge","basic","unsupported-algorithm","unsupported-qop","provider-revoke","partial-challenge"):
                                if mode=="partial-challenge":
                                    raw.sendall(f"RTSP/1.0 401 Unauthorized\r\nCSeq: {seq}\r\nWWW-Authenticate: {challenge}".encode())
                                    (markers/"revoke").touch()
                                else:
                                    selected_challenge="Basic realm=owned" if mode=="basic" else challenge
                                    if mode=="unsupported-algorithm":selected_challenge=challenge.replace("SHA-256","SHA-512")
                                    if mode=="unsupported-qop":selected_challenge=challenge.replace('qop="auth"','qop="auth-int"')
                                    send(raw,seq,401,{"WWW-Authenticate":selected_challenge})
                                    if mode=="provider-revoke":
                                        wait_marker(markers/"provider");(markers/"revoke").touch()
                                if mode in ("provider-revoke","partial-challenge","none-challenge","basic","unsupported-algorithm","unsupported-qop"):
                                    if mode=="partial-challenge":
                                        # The server deliberately left part of its response
                                        # unread at cancellation; Windows can close with RST.
                                        # Reader is unbuffered, so even one actual app byte
                                        # fails; only EOF or exact WSAECONNRESET is valid.
                                        try:
                                            assert raw.recv(1)==b"","auth/cleanup byte after partial challenge"
                                            print("PASS partial challenge zero later bytes, EOF",flush=True)
                                        except ConnectionResetError as e:
                                            assert e.winerror==10054,e
                                            print("PASS partial challenge zero later bytes, WSAECONNRESET 10054",flush=True)
                                    else:
                                        assert read_request(f) is None,"auth/cleanup bytes after refusal"
                                    if mode=="provider-revoke":(markers/"release").touch()
                                    break
                            elif mode=="rechallenge":
                                send(raw,seq,401,{"WWW-Authenticate":challenge})
                            elif mode=="redirect":
                                send(raw,seq,302,{"Location":origin+"/other"})
                            elif mode=="wrong-cseq":
                                send(raw,seq+1)
                            else:send(raw,seq)
                        elif method=="DESCRIBE":
                            assert url==origin+"/live" and headers.get("accept")=="application/sdp"
                            control="trackID=1"
                            if mode=="foreign-control":control="rtsp://127.0.0.2:554/live/track"
                            if mode=="dot-control":control="../track"
                            if mode=="query-control":control="track?secret"
                            if mode=="illegal-control":control="track<bad"
                            sdp=("v=0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1;sprop-parameter-sets="+base64.b64encode(SPS).decode()+","+base64.b64encode(PPS).decode()+"\r\na=control:"+control+"\r\n").encode()
                            if mode=="ambiguous-video":sdp+=b"m=video 0 RTP/AVP 98\r\na=rtpmap:98 H264/90000\r\na=control:trackID=2\r\n"
                            base=origin+"/live/"
                            if mode=="foreign-base":base="rtsp://127.0.0.2:554/live/"
                            if mode=="dot-base":base=origin+"/live/../other/"
                            if mode=="query-base":base=origin+"/live/?token"
                            extra={"Content-Type":"application/sdp","Content-Base":base}
                            if mode=="ambiguous-base":extra["Content-Location"]=origin+"/other/"
                            send(raw,seq,headers=extra,body=sdp)
                        elif method=="SETUP":
                            assert url==origin+"/live/trackID=1" and headers.get("transport")=="RTP/AVP/TCP;unicast;interleaved=0-1"
                            if mode=="digest-late" and seq==3:
                                send(raw,seq,401,{"WWW-Authenticate":challenge});continue
                            transport="RTP/AVP/TCP;unicast;interleaved=0-1"
                            if mode=="wrong-transport":transport+=";destination=127.0.0.2"
                            send(raw,seq,headers={"Transport":transport,"Session":"owned-session;timeout=60"})
                        elif method=="PLAY":
                            assert url==origin+"/live/"
                            session={} if mode=="missing-session" else {"Session":"wrong-session" if mode=="wrong-session" else "owned-session"}
                            send(raw,seq,headers=session)
                            if mode in ("none","digest","digest-late","queued-revoke","idle-revoke"):
                                frames=list(packets())
                                if mode=="idle-revoke":frames=frames[:3]
                                raw.sendall(b"".join(frames))
                                if mode in ("queued-revoke","idle-revoke"):
                                    wait_marker(markers/"first");(markers/"sent").touch()
                            else:assert mode in ("missing-session","wrong-session")
                        else:raise AssertionError(f"unexpected request {method}")
            except BaseException as e:
                errors.append(repr(e))
                if mode=="provider-revoke":(markers/"release").touch()
        if mode!="preflight":
            thread=threading.Thread(target=server);thread.start()
        try:
            r=subprocess.run([str(test),str(port),mode,str(markers)],capture_output=True,text=True,timeout=22)
            print(r.stdout.strip(),r.stderr.strip(),flush=True)
            assert r.returncode==0,(mode,r.returncode,r.stderr)
        finally:
            if mode!="preflight":thread.join(13);assert not thread.is_alive(),"owned RTSP server timeout"
        assert not errors,(mode,errors,requests)
        listener.settimeout(.2)
        try:extra,_=listener.accept()
        except socket.timeout:pass
        else:extra.close();raise AssertionError("extra connection")
        if mode=="preflight":
            assert not accepted and not requests and not authorized
        else:
            assert len(accepted)==1 and f"source port={accepted[0]}" in r.stdout
            if mode=="digest":expected=["OPTIONS","OPTIONS","DESCRIBE","SETUP","PLAY"]
            elif mode=="digest-late":expected=["OPTIONS","DESCRIBE","SETUP","SETUP","PLAY"]
            elif mode=="rechallenge":expected=["OPTIONS","OPTIONS"]
            elif mode in ("none","queued-revoke","idle-revoke","missing-session","wrong-session"):expected=["OPTIONS","DESCRIBE","SETUP","PLAY"]
            elif mode in ("digest-none","wrong-transport"):expected=["OPTIONS","DESCRIBE","SETUP"]
            elif mode in ("foreign-control","dot-control","query-control","illegal-control","foreign-base","dot-base","query-base","ambiguous-base","ambiguous-video"):expected=["OPTIONS","DESCRIBE"]
            else:expected=["OPTIONS"]
            assert requests==expected,(mode,requests,expected)
            expected_auth=expected[1:] if mode in ("digest","rechallenge") else expected[3:] if mode=="digest-late" else []
            assert authorized==expected_auth,(mode,authorized)
        print("PASS independent scoped RTSP",mode,"connections",len(accepted),"methods",requests,"digest",authorized,"exact EOF/no cleanup",flush=True)

modes=("preflight","none","digest","digest-late","queued-revoke","idle-revoke","none-challenge","digest-none","basic","unsupported-algorithm","unsupported-qop","partial-challenge","provider-revoke","rechallenge","redirect","wrong-cseq","foreign-base","dot-base","query-base","ambiguous-base","ambiguous-video","foreign-control","dot-control","query-control","illegal-control","wrong-transport","missing-session","wrong-session")
with tempfile.TemporaryDirectory(prefix="contour-rtsp-scoped-owned-") as root:
    for mode in modes:
        markers=pathlib.Path(root)/mode;markers.mkdir()
        run(mode,markers)
print(f"PASS {len(modes)} owned scoped RTSP cases, exact H264, no audio/TEARDOWN/reconnect")
