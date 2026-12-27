"""Owned local silent WAV fixture, never fetches external media."""
import http.server
import io
import subprocess
import sys
import threading
import wave

stream=io.BytesIO()
with wave.open(stream,"wb") as wav:
    wav.setnchannels(1);wav.setsampwidth(2);wav.setframerate(16000);wav.writeframes(b"\0"*(8*16000*2))
body=stream.getvalue()
class Handler(http.server.BaseHTTPRequestHandler):
    def do_HEAD(self): self.serve(False)
    def do_GET(self): self.serve(True)
    def serve(self,send):
        if self.path!="/owned.wav": self.send_error(404);return
        start,end=0,len(body)-1
        requested=self.headers.get("Range")
        if requested:
            try:
                first,last=requested.removeprefix("bytes=").split("-",1)
                start=int(first);end=min(int(last),end) if last else end
                if not 0<=start<=end: raise ValueError()
            except ValueError:self.send_error(416);return
        self.server.requests+=1
        self.send_response(206 if requested else 200)
        if requested:self.send_header("Content-Range",f"bytes {start}-{end}/{len(body)}")
        self.send_header("Content-Type","audio/wav")
        self.send_header("Accept-Ranges","bytes")
        self.send_header("Content-Length",str(end-start+1));self.end_headers()
        if send:
            try:self.wfile.write(body[start:end+1])
            except (BrokenPipeError,ConnectionResetError):pass
    def log_message(self,*args):pass
server=http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler);server.requests=0
thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
try:
    result=subprocess.run([sys.argv[1],f"http://127.0.0.1:{server.server_port}/owned.wav"],timeout=85)
    if result.returncode==0 and server.requests==0:raise RuntimeError("No owned HTTP media request")
    sys.exit(result.returncode)
finally:server.shutdown();server.server_close()
