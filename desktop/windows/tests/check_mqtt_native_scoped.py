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
    encoded=bytearray();n=len(body)
    while True:
        digit=n%128;n//=128;encoded.append(digit|(128 if n else 0))
        if not n:break
    return bytes([0x31 if retain else 0x30])+bytes(encoded)+body
def cert(root,tag,ip):
    pem,key,der=[root/(tag+s) for s in (".pem",".key",".cer")]
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(pem),"-days","1","-subj","/CN=Contour owned Native MQTT "+tag,"-addext","subjectAltName=IP:"+ip,"-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(pem),"-outform","DER","-out",str(der)],check=True)
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.load_cert_chain(pem,key)
    return context,der,hashlib.sha1(der.read_bytes()).hexdigest()
def run(root,scenario,context=None):
    marker=root/"signal"
    def path(s):return root/("signal."+s)
    for s in ("sub","sub-go","bulk-go","unsub","unsub-go","published","revoked","late","provider","provider-eof"):path(s).unlink(missing_ok=True)
    events,errors=[],[]
    def wait(s):
        end=time.monotonic()+9
        while not path(s).exists():
            assert time.monotonic()<end,s+" marker missing";time.sleep(.005)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1",0));listener.listen(4);listener.settimeout(12);port=listener.getsockname()[1]
        def server():
            try:
                raw,peer=listener.accept();assert peer[0]=="127.0.0.1" and peer[1]
                events.append(("accepted",peer[1]));raw.settimeout(12)
                with raw:
                    sock=raw
                    try:
                        if context:sock=context.wrap_socket(raw,server_side=True,suppress_ragged_eofs=False)
                        if scenario=="reject":
                            assert sock.recv(1)==b"","TLS rejection leaked app data"
                            events.append("tls-reject");return
                        def abrupt():
                            if context:
                                try:v=sock.recv(1)
                                except ssl.SSLEOFError:pass
                                else:raise AssertionError(f"expected abrupt TLS EOF, got {len(v)} bytes/clean notify")
                            else:assert sock.recv(1)==b"","later app/data/DISCONNECT"
                        if scenario=="tls-provider-stop":
                            abrupt();events.append("provider-eof-zero-connect");path("provider-eof").write_text("closed");return
                        expected=field(b"MQTT")+bytes([4,0xc2 if context else 2,0,30])+field(b"fixture-client")
                        if context:expected+=field(b"fixture-user")+field(b"fixture-password")
                        assert packet(sock)==(0x10,expected),"nonexact CONNECT"
                        events.append("connect");sock.sendall(b"\x20\x02\x00\x00")
                        h,body=packet(sock);assert h==0x82 and body==b"\x00\x01"+field(b"owned/#")+b"\x00"
                        events.append("sub-1")
                        if scenario not in ("outstanding","outstanding-stop","missing-suback"):
                            sock.sendall(publish(b"owned/pre",b"drop",True)+publish(b"other/pre",b"drop"))
                        path("sub").write_text("actual pending")
                        def eof():
                            abrupt();events.append("abrupt-eof");wait("revoked");events.append("native-revoked")
                            try:sock.sendall(b"\x90\x03\x00\x01\x00"+publish(b"owned/late",b"late"))
                            except (OSError,ssl.SSLError):pass
                            events.append("late-attempt");path("late").write_text("attempted")
                        if scenario in ("outstanding","outstanding-stop","missing-suback"):
                            eof();return
                        wait("sub-go");sock.sendall(b"\x90\x03\x00\x01\x00")
                        events.append("suback-1")
                        sock.sendall(publish(b"other/no",b"drop")+publish(b"owned/data",b"\x00\x0d\xffx",True)+publish(b"owned/\xe2\x80\xae",b"ok"))
                        wait("bulk-go")
                        for _ in range(150):sock.sendall(publish(b"owned/bulk",b"a"*512))
                        events.append("bulk150")
                        h,body=packet(sock);assert h==0xa2 and body==b"\x00\x02"+field(b"owned/#"),"nonexact UNSUBSCRIBE or local duplicate escaped"
                        events.append("unsub-2");sock.sendall(publish(b"owned/removed",b"drop"));path("unsub").write_text("actual pending")
                        wait("unsub-go");sock.sendall(b"\xb0\x02\x00\x02");events.append("unsuback-2")
                        sock.sendall(publish(b"owned/removed",b"drop"))
                        assert packet(sock)==(0x31,field(b"owned/output")+b"\x00p\xff");events.append("retain")
                        assert packet(sock)==(0x30,field(b"owned/output")+b"n");events.append("nonretain");path("published").write_text("observed")
                        eof()
                    except (ssl.SSLError,ConnectionResetError):
                        if scenario!="reject":raise
                        events.append("tls-reject")
                    finally:sock.close()
            except BaseException as e:errors.append(repr(e))
        if scenario!="preflight":
            thread=threading.Thread(target=server);thread.start()
        try:
            result=subprocess.run([str(test),str(port),"tls" if context else "plain",scenario,str(marker)],capture_output=True,text=True,timeout=35)
            print(result.stdout.strip(),result.stderr.strip(),flush=True)
            assert result.returncode==0,(scenario,result.returncode,result.stderr)
        finally:
            if scenario!="preflight":
                thread.join(16);assert not thread.is_alive(),"broker hung"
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
            elif scenario=="tls-provider-stop":expected=["provider-eof-zero-connect"]
            elif scenario in ("outstanding","outstanding-stop","missing-suback"):expected=["connect","sub-1"]+tail
            else:expected=["connect","sub-1","suback-1","bulk150","unsub-2","unsuback-2","retain","nonretain"]+tail
            assert events[1:]==expected,(scenario,events)
        print("PASS independent native scoped MQTT",scenario,"TLS" if context else "plain",events,flush=True)
with tempfile.TemporaryDirectory(prefix="contour-native-scoped-mqtt-") as directory:
    root=pathlib.Path(directory);trusted,der,thumb=cert(root,"correct","127.0.0.1");wrong,wrong_der,wrong_thumb=cert(root,"wrong","127.0.0.2")
    imported=[]
    try:
        for scenario in ("preflight","full","outstanding","outstanding-stop","missing-suback"):run(root,scenario)
        run(root,"reject",trusted)
        for file,fingerprint in ((der,thumb),(wrong_der,wrong_thumb)):
            subprocess.run(["certutil","-f","-addstore","Root",str(file)],check=True,timeout=15);imported.append(fingerprint)
        run(root,"reject",wrong);run(root,"tls-provider-stop",trusted);run(root,"full",trusted)
    finally:
        for fingerprint in reversed(imported):subprocess.run(["certutil","-delstore","Root",fingerprint],check=True,timeout=15)
print("PASS nine independent native scoped MQTT worker cases")
