"""Owned loopback speed fixture, no internet traffic or private data."""
import http.server
import subprocess
import sys
import threading
import urllib.parse
import time

class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        parts=urllib.parse.urlsplit(self.path)
        if parts.path=="/ping":
            with self.server.lock:self.server.pings+=1
            self.send_response(204);self.end_headers();return
        if parts.path!="/down":self.send_error(404);return
        try:size=int(urllib.parse.parse_qs(parts.query)["bytes"][0])
        except (ValueError,KeyError):self.send_error(400);return
        if not 0<size<=1048576:self.send_error(400);return
        self.send_response(200);self.send_header("Content-Type","application/octet-stream");self.send_header("Content-Length",str(size));self.end_headers()
        remaining=size
        while remaining:
            n=min(65536,remaining);self.wfile.write(b"x"*n);remaining-=n
            time.sleep(0.005)
        with self.server.lock:self.server.down+=size
    def do_POST(self):
        if self.path!="/up" or self.headers.get("Content-Type")!="application/octet-stream":self.send_error(404);return
        size=int(self.headers.get("Content-Length","0"))
        if not 0<size<=1048576:self.send_error(400);return
        remaining=size
        while remaining:
            data=self.rfile.read(min(65536,remaining))
            if not data:self.send_error(400);return
            remaining-=len(data);time.sleep(0.005)
        with self.server.lock:self.server.up+=size
        self.send_response(204);self.end_headers()
    def log_message(self,*args):pass
server=http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler);server.down=0;server.up=0;server.pings=0;server.lock=threading.Lock()
threading.Thread(target=server.serve_forever,daemon=True).start()
try:
    subprocess.run([sys.argv[1],f"http://127.0.0.1:{server.server_port}/"],check=True,timeout=45)
    assert server.down==2*1024*1024 and server.up==2*1024*1024 and server.pings>=3,"Real payload/HTTP ping fixture mismatch"
    print("PASS independent server counters for 2 MiB download and upload")
finally:server.shutdown();server.server_close()
