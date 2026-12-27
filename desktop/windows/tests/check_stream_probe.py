"""Owned synthetic HLS and MPEG-TS sample. No public streaming content."""
import http.server,os,sys,threading,subprocess,tempfile,pathlib
def crc(data):
    value=0xffffffff
    for b in data:
        value^=b<<24
        for _ in range(8):value=((value<<1)^0x04c11db7)&0xffffffff if value&0x80000000 else (value<<1)&0xffffffff
    return value.to_bytes(4,"big")
def packet(pid,section):
    data=bytes([0x47,0x40|(pid>>8),pid&255,0x10,0])+section+crc(section)
    return data+b"\xff"*(188-len(data))
pat=bytes([0,0xb0,13,0,1,0xc1,0,0,0,1,0xe1,0])
pmt=bytes([2,0xb0,23,0,1,0xc1,0,0,0xe1,1,0xf0,0,0x1b,0xe1,1,0xf0,0,0x0f,0xe1,2,0xf0,0])
ts=packet(0,pat)+packet(256,pmt)+bytes([0x47,0x1f,0xff,0x10])+b"\xff"*184
class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def do_GET(self):
        self.server.paths.append(self.path)
        responses={
            "/master.m3u8?secret=original":("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=500000,RESOLUTION=640x360,CODECS=\"avc1,mp4a\"\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1920x1080,CODECS=\"avc1,mp4a\"\nhigh.m3u8?ticket=synthetic\n","application/vnd.apple.mpegurl"),
            "/high.m3u8?ticket=synthetic":("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:5\n#EXTINF:6,\nold.ts\n#EXTINF:6,\nsegment.ts\n","application/vnd.apple.mpegurl"),
            "/segment.ts":(ts,"video/mp2t"),"/direct.ts":(ts,"video/mp2t"),
            "/encrypted":('#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-KEY:METHOD=AES-128,URI="/key"\n#EXTINF:5,\nlocked.ts\n',"application/vnd.apple.mpegurl"),
            "/cross-master":("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=100000\nhttp://127.0.0.1:9/external.m3u8\n","application/vnd.apple.mpegurl"),
            "/byterange":("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-BYTERANGE:200@0\n#EXTINF:6,\nsegment.ts\n","application/vnd.apple.mpegurl"),
            "/oversize":("#EXTM3U\n"+("a"*262145),"application/vnd.apple.mpegurl"),
            "/html":("<html>not media</html>","text/html"),
            "/dash":('<MPD><Period><ContentProtection schemeIdUri="owned-test"/></Period></MPD>',"application/dash+xml")
        }
        responses.update({
            "/channels/01.ts?ticket=owned":(ts,"video/mp2t"),
            "/channels/02.ts?ticket=owned":("<html>not media</html>","text/html"),
            "/channels/03.ts?ticket=owned":('#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-KEY:METHOD=AES-128,URI="/key"\n#EXTINF:5,\nlocked.ts\n',"application/vnd.apple.mpegurl"),
            "/record-vod":("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:8\n#EXTINF:2,\nsegment.ts\n#EXTINF:2,\nsegment.ts\n#EXT-X-ENDLIST\n","application/vnd.apple.mpegurl"),
            "/record-damaged":(ts+b"x","video/mp2t"),
            "/archive/live.ts?token=owned&utc=1799996100&duration=300":(ts,"video/mp2t"),
            "/record-external-audio":("#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio\",URI=\"audio.m3u8\"\n#EXT-X-STREAM-INF:BANDWIDTH=100000\nrecord-vod\n","application/vnd.apple.mpegurl"),
        })
        if self.path=="/record-live":
            seq=self.server.paths.count(self.path)+4
            responses[self.path]=(f"#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:{seq}\n#EXTINF:2,\nsegment.ts\n"+("#EXT-X-ENDLIST\n" if seq>5 else ""),"application/vnd.apple.mpegurl")
        if self.path=="/cross-redirect":
            self.send_response(302);self.send_header("Location","http://127.0.0.1:9/external");self.end_headers();return
        if self.path=="/r403":self.send_error(403);return
        if self.path not in responses:self.send_error(404);return
        body,mime=responses[self.path];body=body.encode() if isinstance(body,str) else body
        self.send_response(200);self.send_header("Content-Type",mime);self.send_header("Content-Length",str(len(body)));self.end_headers()
        try:self.wfile.write(body)
        except OSError:pass
class Server(http.server.ThreadingHTTPServer):daemon_threads=False;block_on_close=True
with Server(("127.0.0.1",0),Handler) as server:
    server.paths=[];listener=threading.Thread(target=server.serve_forever);listener.start()
    base=f"http://127.0.0.1:{server.server_port}"
    def run(path,expect):subprocess.run([sys.argv[1],base+path,expect],check=True,timeout=60)
    try:
        run("/master.m3u8?secret=original","hls")
        assert server.paths==["/master.m3u8?secret=original","/high.m3u8?ticket=synthetic","/segment.ts"],server.paths
        run("/direct.ts","ts");run("/encrypted","encrypted");run("/cross-master","manifest");run("/byterange","manifest");run("/oversize","manifest");run("/html","invalid");run("/dash","encrypted");run("/r403","denied");run("/cross-redirect","denied")
        assert "/key" not in server.paths and "/locked.ts" not in server.paths and "/old.ts" not in server.paths and "/low.m3u8" not in server.paths,server.paths
        run("/archive/live.ts?token=owned","archive")
        assert server.paths[-1]=="/archive/live.ts?token=owned&utc=1799996100&duration=300",server.paths
        before=len(server.paths);run("/mask-fixture","mask")
        assert sorted(server.paths[before:])==[f"/channels/{n:02d}.ts?ticket=owned" for n in range(1,5)],server.paths[before:]
        with tempfile.TemporaryDirectory(prefix="contour-record-") as temp:
            root=pathlib.Path(temp)
            def record(url,expect,name):
                p=root/name
                subprocess.run([sys.argv[1],base+url,expect,str(p)],check=True,timeout=35)
                return p
            p=record("/direct.ts","record-ts","direct.ts");assert p.read_bytes()==ts
            p=record("/record-vod","record-vod","vod.ts");assert p.read_bytes()==ts*2
            p=record("/record-live","record-live","live.ts");assert p.read_bytes()==ts*2
            p=record("/record-damaged","record-partial","damaged.ts");assert p.with_suffix(".partial.ts").read_bytes()==ts
            p=record("/encrypted","record-refuse","encrypted.ts");assert not p.exists()
            record("/record-external-audio","record-refuse","audio.ts")
            record("/cross-master","record-refuse","cross.ts")
            record("/direct.ts","record-cancel","cancel.ts")
            p=record("/direct.ts","record-existing","direct.ts");assert p.read_bytes()==ts
            assert not list(root.glob("*.recording-*"))
        assert "/key" not in server.paths and "/locked.ts" not in server.paths and "/audio.m3u8" not in server.paths
        if os.environ.get("CONTOUR_TEST_TLS_URL"):subprocess.run([sys.argv[1],os.environ["CONTOUR_TEST_TLS_URL"],"reject-tls"],check=True,timeout=45)
        print("PASS owned HLS quality, last live segment, CRC PAT/PMT, no key or cross-origin requests, bounded sample")
    finally:server.shutdown();listener.join()
