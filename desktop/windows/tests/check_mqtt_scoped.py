"""Mandatory independent MQTT3.1.1 fixture. Only owned disposable loopback."""
import ctypes, hashlib, os, pathlib, shutil, socket, ssl, subprocess, sys, tempfile, threading, time
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    raise RuntimeError("Requires disposable elevated Windows CI")
test=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    p=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if p.is_file():openssl=str(p)
if not openssl:raise RuntimeError("OpenSSL unavailable")
def field(s):return len(s).to_bytes(2,"big")+s
def read_exact(sock,n):
    out=b""
    while len(out)<n:
        b=sock.recv(n-len(out))
        if not b:raise EOFError("connection closed")
        out+=b
    return out
def packet(sock):
    h=read_exact(sock,1)[0];n=0
    for shift in range(0,28,7):
        b=read_exact(sock,1)[0];n|=(b&127)<<shift
        if b<128:break
    else:raise AssertionError("malformed length")
    assert n<=256*1024
    return h,read_exact(sock,n)
def publish(topic,payload,retain=False):
    body=field(topic)+payload
    assert len(body)<128
    return bytes([0x31 if retain else 0x30,len(body)])+body
def cert(root,tag,ip):
    pem,key,der=[root/(tag+s) for s in (".pem",".key",".cer")]
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(pem),"-days","1","-subj","/CN=Contour owned MQTT "+tag,"-addext","subjectAltName=IP:"+ip,"-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(pem),"-outform","DER","-out",str(der)],check=True)
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.load_cert_chain(pem,key)
    return context,der,hashlib.sha1(der.read_bytes()).hexdigest()
def run(root,scenario,context=None):
    marker=root/"signal";revoked=root/"signal.revoked";late=root/"signal.late"
    for p in (marker,revoked,late):p.unlink(missing_ok=True)
    events,errors=[],[]
    with socket.socket() as listener:
        listener.bind(("127.0.0.1",0));listener.listen(4);listener.settimeout(12);port=listener.getsockname()[1]
        def server():
            try:
                raw,peer=listener.accept();assert peer[0]=="127.0.0.1" and peer[1]
                events.append(("accepted",peer[1]));raw.settimeout(35)
                with raw:
                    sock=raw
                    try:
                        if context:sock=context.wrap_socket(raw,server_side=True,suppress_ragged_eofs=False)
                        if scenario=="reject":
                            assert sock.recv(1)==b"","TLS rejection leaked app data"
                            events.append("tls-reject");return
                        if scenario in ("provider","tls-provider"):
                            if context:
                                try:v=sock.recv(1)
                                except ssl.SSLEOFError:pass
                                else:raise AssertionError(f"provider gate expected abrupt TLS EOF; {len(v)} app bytes/clean notify")
                            else:assert sock.recv(1)==b"","provider gate leaked CONNECT"
                            events.append("provider-eof-zero-connect");marker.write_text("closed");return
                        auth=bool(context) or scenario in ("session","auth-denied","missing-connack")
                        expected=field(b"MQTT")+bytes([4,0xc2 if auth else 2,0,30])+field(b"fixture-client")
                        if auth:expected+=field(b"fixture-user")+field(b"fixture-password")
                        assert packet(sock)==(0x10,expected),"nonexact CONNECT"
                        events.append("connect")
                        if scenario=="missing-connack":
                            started=time.monotonic()
                            assert sock.recv(1)==b"","app before missing CONNACK timeout"
                            assert 7.0<=time.monotonic()-started<15,"broker did not observe bounded CONNACK timeout"
                            events.append("connack-timeout-eof");return
                        if scenario in ("session","auth-denied"):
                            sock.sendall(b"\x20\x02\x01\x00" if scenario=="session" else b"\x20\x02\x00\x04")
                            assert sock.recv(1)==b"","app after invalid CONNACK";events.append("connack-reject-eof");return
                        sock.sendall(b"\x20\x02\x00\x00")
                        ids=[]
                        def request(kind,filter):
                            h,b=packet(sock);assert h==kind and b[2:]==field(filter)+(b"\x00" if kind==0x82 else b""),"nonexact subscription request"
                            ident=int.from_bytes(b[:2],"big");assert ident and ident not in ids
                            ids.append(ident);events.append(("sub" if kind==0x82 else "unsub",ident,filter.decode("ascii")));return b[:2]
                        def suback(ident):sock.sendall(b"\x90\x03"+ident+b"\x00")
                        def unsuback(ident):sock.sendall(b"\xb0\x02"+ident)
                        def eof():
                            if context:
                                try:v=sock.recv(1)
                                except ssl.SSLEOFError:pass
                                else:raise AssertionError(f"expected abrupt TLS EOF, got {len(v)} bytes/clean notify")
                            else:assert sock.recv(1)==b"","later app wire or DISCONNECT"
                            events.append("abrupt-eof")
                            end=time.monotonic()+8
                            while not revoked.exists():
                                assert time.monotonic()<end,"native sticky revoke marker absent";time.sleep(.005)
                            events.append("native-revoked")
                            try:sock.sendall(b"\x90\x03\x00\x01\x00"+publish(b"owned/late",b"late"))
                            except (OSError,ssl.SSLError):pass
                            events.append("late-attempt");late.write_text("attempted")
                        if scenario=="cap":
                            for i in range(16):suback(request(0x82,b"owned/"+str(i).encode("ascii")))
                            eof();return
                        ident=request(0x82,b"owned/#")
                        if scenario=="missing-suback":
                            eof();return
                        if scenario in ("outstanding","outstanding-stop"):
                            marker.write_text("actual pending subscribe");eof();return
                        if scenario=="wrong-ack":sock.sendall(b"\x90\x03\x00\x7f\x00");eof();return
                        if scenario=="denied":sock.sendall(b"\x90\x03"+ident+b"\x80");eof();return
                        if scenario=="wrong-unsuback":
                            suback(ident);request(0xa2,b"owned/#");sock.sendall(b"\xb0\x02\x00\x7f");eof();return
                        if scenario in ("duplicate-ack","qos1","bad-topic"):
                            suback(ident)
                            if scenario=="duplicate-ack":suback(ident)
                            elif scenario=="qos1":sock.sendall(b"\x32\x06\x00\x01x\x00\x01a")
                            else:sock.sendall(b"\x30\x03\x00\x01\xff")
                            eof();return
                        # Valid pre-ACK retained and foreign publications are
                        # intentionally suppressed, not treated as bad wire.
                        sock.sendall(publish(b"owned/pre",b"drop",True)+publish(b"other/pre",b"drop"))
                        suback(ident)
                        sock.sendall(publish(b"other/no",b"drop")+publish(b"owned",b"p"))
                        for b in publish(b"owned/data",b"\x00\x0d\xffx",True):sock.sendall(bytes([b]));time.sleep(.003)
                        suback(request(0x82,b"owned/+"));sock.sendall(publish(b"owned/child",b"a"))
                        ident=request(0xa2,b"owned/#")
                        sock.sendall(publish(b"owned",b"drop")+publish(b"owned/child",b"b"));unsuback(ident)
                        sock.sendall(publish(b"owned",b"drop")+publish(b"owned/child",b"c"))
                        ident=request(0xa2,b"owned/+");sock.sendall(publish(b"owned/child",b"drop"));unsuback(ident);sock.sendall(publish(b"owned/child",b"drop"))
                        ident=request(0x82,b"#");sock.sendall(publish(b"unrelated",b"drop"));suback(ident)
                        sock.sendall(publish(b"$SYS/unwanted",b"drop")+publish(b"unrelated",b"r"))
                        ident=request(0xa2,b"#");sock.sendall(publish(b"unrelated",b"drop"));unsuback(ident)
                        ident=request(0x82,b"$SYS/#");suback(ident);sock.sendall(publish(b"unrelated",b"drop")+publish(b"$SYS/status",b"s"))
                        assert packet(sock)==(0x31,field(b"owned/output")+b"\x00p\xff");events.append("retain")
                        assert packet(sock)==(0x30,field(b"owned/output")+b"n");events.append("nonretain")
                        if scenario=="ping":
                            assert packet(sock)==(0xc0,b"");events.append("ping");sock.sendall(b"\xd0\x00")
                        eof()
                    except (ssl.SSLError,ConnectionResetError):
                        if scenario!="reject":raise
                        events.append("tls-reject")
                    finally:sock.close()
            except BaseException as e:errors.append(repr(e))
        if scenario!="preflight":
            thread=threading.Thread(target=server);thread.start()
        try:
            result=subprocess.run([str(test),str(port),"tls" if context else "plain",scenario,str(marker)],capture_output=True,text=True,timeout=45 if scenario=="ping" else 22)
            print(result.stdout.strip(),result.stderr.strip(),flush=True)
            assert result.returncode==0,(scenario,result.returncode,result.stderr)
        finally:
            if scenario!="preflight":
                thread.join(38 if scenario=="ping" else 14);assert not thread.is_alive(),"owned broker hung"
        assert not errors,(scenario,errors,events)
        listener.settimeout(.3)
        try:extra,_=listener.accept()
        except socket.timeout:pass
        else:extra.close();raise AssertionError("extra connection/retry")
        if scenario=="preflight":assert not events
        else:
            assert f"source port={events[0][1]}" in result.stdout,(events,result.stdout)
            tail=["abrupt-eof","native-revoked","late-attempt"]
            if scenario=="reject":expected=["tls-reject"]
            elif scenario in ("provider","tls-provider"):expected=["provider-eof-zero-connect"]
            elif scenario in ("session","auth-denied"):expected=["connect","connack-reject-eof"]
            elif scenario=="missing-connack":expected=["connect","connack-timeout-eof"]
            elif scenario=="cap":expected=["connect"]+[("sub",i+1,f"owned/{i}") for i in range(16)]+tail
            elif scenario=="wrong-unsuback":expected=["connect",("sub",1,"owned/#"),("unsub",2,"owned/#")]+tail
            elif scenario in ("wrong-ack","denied","duplicate-ack","qos1","bad-topic","outstanding","outstanding-stop","missing-suback"):expected=["connect",("sub",1,"owned/#")]+tail
            else:
                expected=["connect",("sub",1,"owned/#"),("sub",2,"owned/+"),("unsub",3,"owned/#"),("unsub",4,"owned/+"),("sub",5,"#"),("unsub",6,"#"),("sub",7,"$SYS/#"),"retain","nonretain"]+(["ping"] if scenario=="ping" else [])+tail
            assert events[1:]==expected,(scenario,events)
        print("PASS independent scoped MQTT",scenario,"TLS" if context else "plain",events,flush=True)
with tempfile.TemporaryDirectory(prefix="contour-scoped-mqtt-") as directory:
    root=pathlib.Path(directory);trusted,der,thumb=cert(root,"correct","127.0.0.1");wrong,wrong_der,wrong_thumb=cert(root,"wrong","127.0.0.2")
    imported=[]
    try:
        for scenario in ("preflight","provider","session","auth-denied","missing-connack","wrong-ack","denied","duplicate-ack","qos1","bad-topic","wrong-unsuback","outstanding","outstanding-stop","missing-suback","cap","ping"):run(root,scenario)
        run(root,"reject",trusted)
        for file,fingerprint in ((der,thumb),(wrong_der,wrong_thumb)):
            subprocess.run(["certutil","-f","-addstore","Root",str(file)],check=True,timeout=15);imported.append(fingerprint)
        run(root,"reject",wrong);run(root,"tls-provider",trusted);run(root,"full",trusted)
    finally:
        for fingerprint in reversed(imported):subprocess.run(["certutil","-delstore","Root",fingerprint],check=True,timeout=15)
print("PASS twenty independent scoped MQTT cases, exact operations and no fallback/DISCONNECT")
