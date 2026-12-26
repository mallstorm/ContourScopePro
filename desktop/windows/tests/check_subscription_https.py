"""Owned CI-only HTTPS fixture. No external requests, no application machine changes."""
import http.server
import pathlib
import shutil
import ssl
import subprocess
import tempfile
import threading
import sys
import os
import base64

cli=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    candidate=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if candidate.is_file():openssl=str(candidate)
if not openssl:raise RuntimeError("OpenSSL fixture tool unavailable")
BODY=base64.b64encode(b"socks5://one:two@127.0.0.1:1080\nhttp://127.0.0.1:3128\nhttp://127.0.0.1:3128#duplicate\nunsupported\n")
class Handler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        import struct
        n=int(self.headers.get("Content-Length","0"))
        q=self.rfile.read(n)
        if n<17 or n>512 or self.headers.get("Content-Type")!="application/dns-message":
            self.send_error(400);return
        kind=int.from_bytes(q[-4:-2],"big")
        if kind not in (1,28):
            self.send_error(400);return
        if self.path=="/dns-http-error":
            self.send_error(503);return
        if self.path=="/dns-redirect":
            self.send_response(302);self.send_header("Location","/dns");self.end_headers();return
        answer=bytearray(q)
        if self.path=="/dns-nx":
            answer[2:4]=b"\x81\x83"
        else:
            answer[2:4]=b"\x81\x80";answer[6:8]=b"\x00\x01"
            owner=b"\xc0\x0c" if self.path!="/dns-other" else b"\x05other\x03com\x00"
            data=b"\xc0\x00\x02\x01" if kind==1 else bytes.fromhex("20010db8000000000000000000000001")
            answer.extend(owner+struct.pack("!HHIH",kind,1,60,len(data))+data)
        if self.path=="/dns-bad-id":answer[0]=1
        self.send_response(200)
        self.send_header("Content-Type","text/html" if self.path=="/dns-html" else "application/dns-message")
        self.send_header("Content-Length",str(len(answer)));self.end_headers()
        self.wfile.write(answer)

    def do_GET(self):
        if self.path=="/redirect":
            self.send_response(302);self.send_header("Location","/fixture");self.end_headers();return
        if self.path=="/cross":
            self.send_response(302);self.send_header("Location",f"https://localhost:{self.server.server_port}/fixture");self.end_headers();return
        if self.path=="/oversize":
            self.send_response(200);self.send_header("Content-Length",str(1024*1024+1));self.end_headers()
            try:self.wfile.write(b"x"*(1024*1024+1))
            except (BrokenPipeError,ConnectionResetError):pass
            return
        if self.path=="/source":
            body=b"8.8.8.8:8080\n8.8.8.8:8080\nhttp://1.1.1.1:3128\ninvalid\n"
            self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path!="/fixture":
            self.send_response(404);self.end_headers();return
        self.send_response(200);self.send_header("Content-Length",str(len(BODY)));self.end_headers();self.wfile.write(BODY)
    def log_message(self,*args):pass

with tempfile.TemporaryDirectory(prefix="contour-subscription-") as tmp:
    tmp=pathlib.Path(tmp);cert=tmp/"cert.pem";key=tmp/"key.pem";der=tmp/"cert.cer"
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI subscription fixture","-addext","subjectAltName=IP:127.0.0.1","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    import hashlib
    thumb=hashlib.sha1(der.read_bytes()).hexdigest()
    server=http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler)
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.load_cert_chain(str(cert),str(key));server.socket=context.wrap_socket(server.socket,server_side=True)
    thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
    base=f"https://127.0.0.1:{server.server_port}"
    def run(url,expect):
        subprocess.run([str(cli),url,expect],check=True,timeout=35)
    def dns(path,expect):
        if len(sys.argv)>=5:subprocess.run([sys.argv[4],base+path,expect],check=True,timeout=30)
    trusted=False
    try:
        run(base+"/fixture","reject")
        dns("/dns","reject")
        # Never alter a developer or user PC trust store. Only the disposable, elevated GitHub VM.
        if os.environ.get("GITHUB_ACTIONS")!="true":
            print("Untrusted TLS rejected; positive fixture trust is CI-only")
            sys.exit(77)
        print("Installing ephemeral fixture root in disposable runner",flush=True)
        # Current-user Root insertion prompts on Windows; machine root on an elevated CI VM does not.
        subprocess.run(["certutil","-f","-addstore","Root",str(der)],check=True,timeout=15)
        trusted=True
        run(base+"/fixture","success")
        run(base+"/source","source")
        if len(sys.argv)>=4:
            subprocess.run([sys.argv[2],sys.argv[3],"--https",base+"/fixture"],check=True,timeout=30)
        dns("/dns","answered")
        dns("/dns-other","no_address")
        dns("/dns-nx","dns_error")
        for path in ("/dns-bad-id","/dns-html","/dns-http-error","/dns-redirect"):dns(path,"reject")
        run(base+"/redirect","success")
        run(base+"/cross","reject")
        run(base+"/oversize","reject")
        run(base+"/missing","reject")
        run("http://127.0.0.1:"+str(server.server_port)+"/fixture","reject")
    finally:
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
        server.shutdown();server.server_close()
print("HTTPS subscription fixture passed (certificate removed)")
