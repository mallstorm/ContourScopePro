"""Owned CI-only HTTPS fixture. No external requests, no application machine changes."""
import http.server
import pathlib
import shutil
import ssl
import subprocess
import tempfile
import threading
import time
import sys
import os
import base64
import socketserver
import socket
import select
import struct
import zlib
import json
import urllib.parse

cli=pathlib.Path(sys.argv[1]).resolve()
openssl=shutil.which("openssl")
if not openssl:
    candidate=pathlib.Path(os.environ.get("ProgramFiles",r"C:\Program Files"))/"Git"/"usr"/"bin"/"openssl.exe"
    if candidate.is_file():openssl=str(candidate)
if not openssl:raise RuntimeError("OpenSSL fixture tool unavailable")
BODY=base64.b64encode(b"socks5://one:two@127.0.0.1:1080\nhttp://127.0.0.1:3128\nhttp://127.0.0.1:3128#duplicate\nunsupported\n")
class Handler(http.server.BaseHTTPRequestHandler):
    def metrics_json(self,data,status=200):
        body=json.dumps(data).encode();self.send_response(status);self.send_header('Content-Type','application/json');self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body)
    def do_POST(self):
        import struct
        n=int(self.headers.get("Content-Length","0"))
        q=self.rfile.read(n)
        if urllib.parse.unquote(self.path)=="/webmasters/v3/sites/sc-domain:example.com/searchAnalytics/query":
            if self.headers.get("Authorization")!="Bearer FixtureToken" or self.headers.get("Content-Type")!="application/json":
                self.send_error(403);return
            data=json.loads(q)
            if data.get("rowLimit")!=1 or data.get("dataState")!="final" or data.get("type")!="web":
                self.send_error(400);return
            self.server.metric_calls+=1
            self.metrics_json({"rows":[{"clicks":0,"impressions":20,"ctr":0,"position":10}]});return
        if self.path in ("/dns-custom","/dns-custom-redirect","/dns-custom-hit","/dns-custom-gateway"):
            expected_host=("127.0.0.1" if self.path=="/dns-custom-gateway" else "contour-ci.example.com")+f":{self.server.server_port}"
            if self.headers.get("Host")!=expected_host or self.headers.get("Content-Type")!="application/dns-message" or not 17<=n<=512:
                self.send_error(400);return
            if self.path=="/dns-custom-hit":
                self.server.custom_redirect_hits+=1;self.send_error(500);return
            off=12;labels=[]
            while off<len(q) and q[off]:
                length=q[off];off+=1
                if length>63 or off+length>len(q):self.send_error(400);return
                labels.append(q[off:off+length]);off+=length
            off+=1
            if off+4>len(q) or b".".join(labels).lower()!=b"contour-ci.example.com":
                self.send_error(400);return
            kind,cls=struct.unpack_from("!HH",q,off)
            if kind not in (1,28) or cls!=1:self.send_error(400);return
            if self.path=="/dns-custom-redirect":
                self.server.custom_redirect_calls+=1;self.send_response(302);self.send_header("Location","/dns-custom-hit");self.send_header("Content-Length","0");self.end_headers();return
            (self.server.custom_gateway_requests if self.path=="/dns-custom-gateway" else self.server.custom_doh_requests).append(kind)
            answer=bytearray(q[:off+4]);answer[2:4]=b"\x81\x80";answer[4:12]=struct.pack("!HHHH",1,1,0,0)
            data=b"\x7f\x00\x00\x01" if kind==1 else bytes.fromhex("00000000000000000000000000000001")
            answer.extend(b"\xc0\x0c"+struct.pack("!HHIH",kind,1,60,len(data))+data)
            self.send_response(200);self.send_header("Content-Type","application/dns-message");self.send_header("Content-Length",str(len(answer)));self.end_headers();self.wfile.write(answer);return
        if n<17 or n>512 or self.headers.get("Content-Type")!="application/dns-message":
            self.send_error(400);return
        kind=int.from_bytes(q[-4:-2],"big")
        if kind not in (1,28):
            self.send_error(400);return
        if self.path=="/dns-access":self.server.dns_access_calls+=1
        if self.path=="/dns-matrix":self.server.matrix_dns_calls+=1
        if self.path in ("/dns-http-403","/dns-http-429"):self.send_error(int(self.path[-3:]));return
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
            data=(b"\x7f\x00\x00\x01" if self.path in ("/dns-access","/dns-matrix") else b"\xc0\x00\x02\x01") if kind==1 else bytes.fromhex("20010db8000000000000000000000001")
            answer.extend(owner+struct.pack("!HHIH",kind,1,60,len(data))+data)
        if self.path=="/dns-bad-id":answer[0]=1
        self.send_response(200)
        self.send_header("Content-Type","text/html" if self.path=="/dns-html" else "application/dns-message")
        self.send_header("Content-Length",str(len(answer)));self.end_headers()
        self.wfile.write(answer)

    def do_HEAD(self):
        if self.path in ("/matrix-200","/matrix-403","/matrix-switch") and self.headers.get("Host")==f"contour-ci.example.com:{self.server.server_port}":
            self.server.matrix_head_calls+=1
            if self.path=="/matrix-switch":self.server.matrix_switch_calls+=1
            self.send_response(200 if self.path=="/matrix-200" or (self.path=="/matrix-switch" and self.server.matrix_switch_calls==1) else 403);self.send_header("Content-Length","0");self.end_headers();return
        if self.path=="/dns-service" and self.headers.get("Host")==f"contour-ci.example.com:{self.server.server_port}":
            self.server.dns_head_calls+=1
            self.send_response(403);self.send_header("Content-Length","0");self.end_headers();return
        self.send_error(404)
    def do_GET(self):
        if self.path in ("/dpi-home","/dpi-asset","/dpi-asset-wrong","/dpi-empty","/dpi-jpeg","/dpi-jpeg-wrong-mime","/dpi-jpeg-invalid"):
            self.server.dpi_content_calls.append(self.path)
            if self.path=="/dpi-home":body=b"<html>"+b"owned bounded prefix "*6000+b"<title>Owned DPI</title></html>";mime="text/html; charset=utf-8"
            elif self.path=="/dpi-empty":self.send_response(204);self.send_header("Content-Length","0");self.end_headers();return
            elif self.path.startswith("/dpi-jpeg"):
                body=base64.b64decode("/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAYEBQYFBAYGBQYHBwYIChAKCgkJChQODwwQFxQYGBcUFhYaHSUfGhsjHBYWICwgIyYnKSopGR8tMC0oMCUoKSj/2wBDAQcHBwoIChMKChMoGhYaKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCj/wAARCAAgADADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDkfh54YSJYmkUKPU11XgvRpr+be6cO+9uMFiTnJrpdC0HfpFzJOu1PJZFGM4LDAH5kUT+LdE8JaXeR2sv23WIYpNsFvhhE4VvvsflGGXBHJGfumssTj5YmE4UE40r2/vT8vR9u2svKKWYVa9XD0KKcpRTk0vlv0Wz1Zb8IaMhu2naEh5naQRjnGTnrWH/wmWkW99dyaURqV/K7NEEGYY8kEbmBwRhuik8ggkda4xdX1vxBb3lxcymGzVHlS0U4jAABAfGN/Kg5PQ5xjpTvCGkiO0Z1ibyY0LsQOWAGeK1q5fTUXVzB+79ikt2/7z6+fRdG+t4DKop4aWPnd6yklt03f33St62Ks+qav4o124e8vWuIjcM0aRn9ygDNt2jocA4DHJxxk1oeHfDrPrV3NcckTMCxHYHA/QCuo8B+HobSFJLjCIBkk+g610Hg7SIooRc38sVtapjLSuERcnAyTx1OPxp43MlRk48qc0ko01tHza89POXps45nHkw9CirKUpSsu+nTru/6Z5x4x8aarr3h1tPs4jp1hMyxlbdyWkyBkO/GVwG4AA+bkHANUrTw9Da+GnMw2+YyIgx95twOPyB/Kupm0MWtnp0JjU73L7f4sgAD8PmNdNJoUktrp0Mked8hcHoF2jGMf8C/SrqY2OGcIRinUbbUV8MfX7vV21ezLxuZUMFTrUqCUYxgo+vN+Lfvbs5yw0SZtBuDEpRCqpjHUFgDn8DXWWmlR6R4Xu7hxEu2L5jIcKqkgMxPYAEmsPxx460PQdHg0/RWTU9XZ8oYhugjIXqzjhvvjhSeRg47cB4hl1nxDpUEmrXkhga5U+Qp2RLw5Hy9DjPU5PTk1hRw2Kxc20/fk/em/s26Jdba9orz1Rg8Li8Vzzm/ZwhTsr73d3dLput91qdrq3jq003SruPQ4I9RuDE0bTtnyY2LbQAOC45PIIHIILciuGkuNQ1jS7mXVLya4cRMis3CIWUL8ijhcnbkgD1960zpMn9hpDAgEM0ixsSOSOW/DlR+tdfDocVl4cxJGS0zpGgA6nO7n2wpropTw2DhJYR7v36r1b78r6eq1fTu+rnwmVfwkuaFJ6ve7v8AhtorH//Z") if self.path!="/dpi-jpeg-invalid" else b"\xff\xd8\xff"+b"invalid"*100+b"\xff\xd9"
                assert len(body)>512;mime="image/png" if self.path=="/dpi-jpeg-wrong-mime" else "image/jpeg"
            else:
                def chunk(kind,data):return struct.pack("!I",len(data))+kind+data+struct.pack("!I",zlib.crc32(kind+data)&0xffffffff)
                pixels=b"".join(b"\0"+bytes(((x*37+y*47+c*91)&255 for x in range(64) for c in range(3))) for y in range(64))
                body=b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack("!2I5B",64,64,8,2,0,0,0))+chunk(b"IDAT",zlib.compress(pixels))+chunk(b"IEND",b"");assert len(body)>128
                mime="image/png" if self.path=="/dpi-asset" else "text/html"
            self.send_response(200);self.send_header("Content-Type",mime);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path=="/dns-custom-target" and self.headers.get("Host")==f"contour-ci.example.com:{self.server.server_port}":
            self.server.custom_gateway_hits+=1;body=b"owned custom DNS";self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path=="/source-conditional":
            if self.headers.get("X-Injected") is not None:self.send_error(400);return
            if self.headers.get("If-None-Match")=='"owned-v1"' and self.headers.get("If-Modified-Since")=="Sat, 26 Dec 2026 00:00:00 GMT":
                self.send_response(304); self.end_headers(); return
            if self.headers.get("If-None-Match") is not None or self.headers.get("If-Modified-Since") is not None:
                self.send_error(400);return
            body=b"127.0.0.1:3128\n";self.send_response(200);self.send_header("ETag",'"owned-v1"');self.send_header("Last-Modified","Sat, 26 Dec 2026 00:00:00 GMT");self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path=="/native-socks":
            self.server.native_socks_calls+=1
            body=b"owned native socks";self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path=="/incremental-gated":
            self.server.incremental_gate_calls+=1
            self.server.incremental_seen.write_text("actual request",encoding="utf-8")
            deadline=time.monotonic()+10
            while not self.server.incremental_release.exists() and time.monotonic()<deadline: time.sleep(.02)
            try:self.send_response(204);self.send_header("Content-Length","0");self.end_headers()
            except (OSError,ConnectionError):pass
            return
        if self.path.startswith("/pair-"):
            self.server.pair_calls+=1
            status=int(self.path.rsplit("-",1)[1])
            self.send_response(status);self.send_header("Content-Length","0");self.end_headers();return
        if self.path.startswith("/control-"):
            self.server.control_calls+=1
            status=204 if self.path=="/control-204" else 429 if self.path=="/control-429" else 302
            self.send_response(status)
            if status==302:self.send_header("Location","/fixture-leak")
            self.send_header("Content-Length","0");self.end_headers();return
        if self.path.startswith("/identity-"):
            self.server.identity_calls+=1
            body={"ip":"8.8.4.4","country":"us"}
            if self.path in ("/identity-reference","/identity-same"):body={"ip":"1.1.1.1","country":"AU"}
            elif self.path=="/identity-reference-v6":body={"ip":"2606:4700:4700::1111","country":"AU"}
            elif self.path=="/identity-unknown":body.pop("country")
            elif self.path=="/identity-bad":body={"ip":"127.0.0.1","country":"US"}
            payload=json.dumps(body).encode()
            self.send_response(200);self.send_header("Content-Type","text/html" if self.path=="/identity-mime" else "application/json");self.send_header("Content-Length",str(len(payload)));self.end_headers();self.wfile.write(payload);return
        if self.path=="/classic-fixture":
            self.server.classic_get_calls+=1
            body=b"owned classic proxy";self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path=="/dns-service-get" and self.headers.get("Host")==f"contour-ci.example.com:{self.server.server_port}":
            self.server.dns_get_calls+=1
            body=b"owned smart DNS";self.send_response(200);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path=="/epg" or self.path=="/epg-invalid" or self.path=="/epg-oversize":
            body=(b'<tv><programme start="20261227120000 +0300" stop="20261227123000 +0300" channel="first"><title>Owned EPG</title></programme></tv>' if self.path=="/epg" else b"<!DOCTYPE tv><tv/>" if self.path=="/epg-invalid" else b"x"*(4*1024*1024+1))
            self.send_response(200);self.send_header("Content-Type","application/xml");self.send_header("Content-Length",str(len(body)));self.end_headers()
            try:self.wfile.write(body)
            except (OSError,ssl.SSLError):pass
            return
        if self.path=="/fixture-leak":
            self.server.metric_leaks+=1
            self.send_error(500);return
        if self.path.startswith("/pagespeedonline/v5/runPagespeed?"):
            parsed=urllib.parse.urlsplit(self.path);params=urllib.parse.parse_qs(parsed.query)
            if self.headers.get("x-goog-api-key")!="FixtureKey" or "key" in params or params.get("strategy")!=["mobile"]:
                self.send_error(403);return
            self.server.metric_calls+=1
            url=params.get("url",[""])[0]
            if url.startswith("https://redirect.example.com"):
                self.send_response(302);self.send_header("Location","/fixture-leak");self.end_headers();return
            if url.startswith("https://wrong-mime.example.com"):
                self.send_response(200);self.send_header("Content-Type","text/html");self.end_headers();self.wfile.write(b"<html>no</html>");return
            if url.startswith("https://malformed.example.com"):
                self.send_response(200);self.send_header("Content-Type","application/json");self.end_headers();self.wfile.write(b"{bad-json");return
            self.metrics_json({"lighthouseResult":{"categories":{"performance":{"score":0.91}}}});return
        if self.path.startswith("/v4/user"):
            if self.headers.get("Authorization")!="OAuth FixtureToken":self.send_error(403);return
            self.server.metric_calls+=1
            path=urllib.parse.unquote(self.path)
            if path=="/v4/user":self.metrics_json({"user_id":42});return
            if path=="/v4/user/42/hosts":self.metrics_json({"hosts":[{"host_id":"https:example.com:443","ascii_host_url":"https://example.com","verified":True}]});return
            if path=="/v4/user/42/hosts/https:example.com:443/summary":self.metrics_json({"sqi":50,"searchable_pages_count":10,"excluded_pages_count":1});return
            if path=="/v4/user/42/hosts/https:example.com:443/sqi-history":self.metrics_json({"points":[{"date":"2026-12-01T00:00:00,000+0300","value":50}]});return
            self.send_error(404);return
        if self.path=="/iptv":
            body=b'#EXTM3U\n#EXTINF:-1 tvg-id="test",Local test\nhttps://example.test/live?token=test-fixture\n'
            self.send_response(200);self.send_header("Content-Type","application/vnd.apple.mpegurl");self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
        if self.path=="/lookup-redirect":
            self.send_response(302);self.send_header("Location","/lookup");self.end_headers();return
        if self.path.startswith("/lookup"):
            kind="application/rdap+json" if self.path=="/lookup-rdap" else "application/json"
            body=b'{"ip":"1.1.1.1"}'
            if self.path=="/lookup-rdap":body=json.dumps({"objectClassName":"ip network","startAddress":"1.1.1.0","endAddress":"1.1.1.255","name":"Fixture only"}).encode()
            if self.path=="/lookup-html":kind="text/html"
            if self.path=="/lookup-bad":body=b'not json'
            if self.path=="/lookup-big":body=b'x'*2048
            if self.path=="/lookup-depth":body=b'['*60+b'0'+b']'*60
            self.send_response(200);self.send_header("Content-Type",kind);self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body);return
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



def exact(sock,n):
    data=bytearray()
    while len(data)<n:
        chunk=sock.recv(n-len(data))
        if not chunk:raise EOFError("proxy input closed")
        data.extend(chunk)
    return bytes(data)

def nulstr(sock):
    data=bytearray()
    while len(data)<255:
        c=exact(sock,1)
        if c==b"\0":return bytes(data)
        data.extend(c)
    raise ValueError("proxy string too long")

class EchoHeaders(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if not self.path.startswith("/headers-"):self.send_error(404);return
        self.server.calls+=1
        data=dict(self.headers.items())
        if self.path=="/headers-bad":
            data={k:v for k,v in data.items() if k.lower()!="x-contour-probe"};data["X-Contour-Probe"]="stale-or-false"
        if self.path=="/headers-no-marker":data={k:v for k,v in data.items() if k.lower()!="x-contour-probe"}
        body=json.dumps({"headers":data}).encode()
        self.send_response(200);self.send_header("Content-Type","application/json");self.send_header("Content-Length",str(len(body)));self.end_headers();self.wfile.write(body)
    def log_message(self,*args):pass

class ClassicProxy(socketserver.BaseRequestHandler):
    def handle(self):
        client=self.request;client.settimeout(7)
        origin=self.server.target_port;mode=self.server.mode
        host="";forward=None
        try:
            if mode in ("http","https","http-native-noauth"):
                header=bytearray()
                while not header.endswith(b"\r\n\r\n") and len(header)<8192:header.extend(exact(client,1))
                lines=header.decode("ascii").split("\r\n")
                parts=lines[0].split()
                if len(parts)!=3 or parts[0] not in ("CONNECT","GET"):return
                fields={a.lower():b.strip() for a,b in (line.split(":",1) for line in lines[1:] if ":" in line)}
                if (mode=="http-native-noauth" and "proxy-authorization" in fields) or (mode!="http-native-noauth" and fields.get("proxy-authorization")!="Basic "+base64.b64encode(b"one:two").decode()):
                    client.sendall(b"HTTP/1.1 407 Proxy Authentication Required\r\nProxy-Authenticate: Basic realm=\"fixture\"\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");return
                if parts[0]=="GET":
                    target=urllib.parse.urlsplit(parts[1]);host=target.hostname;port=target.port
                    if target.scheme!="http" or host!="contour-ci.example.com" or port!=self.server.plain_port or not target.path.startswith("/headers-"):return
                    forward_fields={k:v for k,v in fields.items() if k not in ("proxy-authorization","proxy-connection","connection")}
                    if target.path=="/headers-anonymous":forward_fields["via"]="1.1 owned.proxy.invalid"
                    elif target.path=="/headers-transparent":forward_fields["x-forwarded-for"]="1.1.1.1, 8.8.4.4"
                    forward_fields["connection"]="close"
                    forward=("GET "+target.path+" HTTP/1.1\r\n"+"".join(k+": "+v+"\r\n" for k,v in forward_fields.items())+"\r\n").encode("ascii")
                    origin=self.server.plain_port
                else:
                    name,port=parts[1].rsplit(":",1);host=name;port=int(port)
            elif mode in ("socks5","socks5-native-noauth"):
                ver,n=exact(client,2)
                method=0 if mode=="socks5-native-noauth" else 2
                if ver!=5 or method not in exact(client,n):client.sendall(b"\x05\xff");return
                client.sendall(bytes((5,method)))
                if method==2:
                    ver,n=exact(client,2);user=exact(client,n);password=exact(client,exact(client,1)[0])
                    if ver!=1 or user!=b"one" or password!=b"two":client.sendall(b"\x01\x01");return
                    client.sendall(b"\x01\x00")
                ver,cmd,rsv,atyp=exact(client,4)
                if (ver,cmd,rsv,atyp)!=(5,1,0,3):return
                host=exact(client,exact(client,1)[0]).decode("ascii");port=int.from_bytes(exact(client,2),"big")
            else:
                ver,cmd,port=struct.unpack("!BBH",exact(client,4));ip=exact(client,4);user=nulstr(client)
                if ver!=4 or cmd!=1 or user!=b"one":client.sendall(b"\0\x5b"+b"\0"*6);return
                if mode=="socks4a":
                    if ip[:3]!=b"\0\0\0" or not ip[3]:return
                    host=nulstr(client).decode("ascii")
                else:host=socket.inet_ntoa(ip)
            if mode not in ("http","https","http-native-noauth") and port==self.server.plain_port:origin=port
            if port!=origin or host not in ("127.0.0.1","contour-ci.example.com"):return
            if mode in ("socks4a","socks5","socks5-native-noauth") and host!="contour-ci.example.com":return
            if mode=="socks4" and host!="127.0.0.1":return
            with socket.create_connection(("127.0.0.1",origin),timeout=3) as upstream:
                upstream.settimeout(7)
                self.server.accepted+=1
                if forward is not None:upstream.sendall(forward)
                elif mode in ("http","https","http-native-noauth"):client.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
                elif mode in ("socks5","socks5-native-noauth"):client.sendall(b"\x05\x00\x00\x01"+b"\0"*6)
                else:client.sendall(b"\0\x5a"+b"\0"*6)
                # A TLS-to-proxy socket may have decrypted unread bytes even after select().
                while True:
                    pending=isinstance(client,ssl.SSLSocket) and client.pending()
                    readable,_,_=select.select([client,upstream],[],[],0.0 if pending else 7)
                    if pending and client not in readable:readable.append(client)
                    if not readable:return
                    for source in readable:
                        chunk=source.recv(16384)
                        if not chunk:return
                        (upstream if source is client else client).sendall(chunk)
        except (OSError,EOFError,ValueError):return

class H2Handler(socketserver.BaseRequestHandler):
    def handle(self):
        from h2.connection import H2Connection
        from h2.config import H2Configuration
        from h2.events import RequestReceived,DataReceived,StreamEnded
        sock=self.request;sock.settimeout(6)
        if sock.selected_alpn_protocol()!="h2":return
        connection=H2Connection(config=H2Configuration(client_side=False,header_encoding="utf-8"))
        connection.initiate_connection();sock.sendall(connection.data_to_send())
        requests={}
        try:
            while True:
                raw=sock.recv(16384)
                if not raw:return
                for event in connection.receive_data(raw):
                    if isinstance(event,RequestReceived):
                        requests[event.stream_id]=(dict(event.headers),bytearray())
                    elif isinstance(event,DataReceived):
                        entry=requests[event.stream_id];entry[1].extend(event.data)
                        connection.acknowledge_received_data(event.flow_controlled_length,event.stream_id)
                    elif isinstance(event,StreamEnded):
                        headers,q=requests.pop(event.stream_id)
                        if headers.get(":method")!="POST" or headers.get(":path")!="/dns-h2" or headers.get("content-type")!="application/dns-message" or not 17<=len(q)<=512:
                            connection.send_headers(event.stream_id,[(":status","400"),("content-length","0")],end_stream=True);continue
                        kind=int.from_bytes(q[-4:-2],"big");answer=bytearray(q)
                        if kind not in (1,28):
                            connection.send_headers(event.stream_id,[(":status","400"),("content-length","0")],end_stream=True);continue
                        answer[2:4]=b"\x81\x80";answer[6:8]=b"\x00\x01"
                        data=b"\xc0\x00\x02\x01" if kind==1 else bytes.fromhex("20010db8000000000000000000000001")
                        answer.extend(b"\xc0\x0c"+struct.pack("!HHIH",kind,1,60,len(data))+data)
                        connection.send_headers(event.stream_id,[(":status","200"),("content-type","application/dns-message"),("content-length",str(len(answer)))])
                        connection.send_data(event.stream_id,answer,end_stream=True)
                        self.server.probes+=1
                response=connection.data_to_send()
                if response:sock.sendall(response)
        except (OSError,KeyError):return

with tempfile.TemporaryDirectory(prefix="contour-subscription-") as tmp:
    tmp=pathlib.Path(tmp);cert=tmp/"cert.pem";key=tmp/"key.pem";der=tmp/"cert.cer"
    subprocess.run([openssl,"req","-x509","-newkey","rsa:2048","-nodes","-keyout",str(key),"-out",str(cert),"-days","1","-subj","/CN=Contour CI subscription fixture","-addext","subjectAltName=IP:127.0.0.1,DNS:contour-ci.example.com","-addext","basicConstraints=critical,CA:TRUE","-addext","extendedKeyUsage=serverAuth"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.run([openssl,"x509","-in",str(cert),"-outform","DER","-out",str(der)],check=True)
    import hashlib
    thumb=hashlib.sha1(der.read_bytes()).hexdigest()
    server=http.server.ThreadingHTTPServer(("127.0.0.1",0),Handler);server.dpi_content_calls=[];server.metric_calls=0;server.metric_leaks=0;server.dns_head_calls=0;server.dns_get_calls=0;server.dns_access_calls=0;server.classic_get_calls=0;server.identity_calls=0;server.control_calls=0;server.pair_calls=0;server.incremental_gate_calls=0;server.native_socks_calls=0;server.matrix_dns_calls=0;server.matrix_head_calls=0;server.matrix_switch_calls=0;server.custom_doh_requests=[];server.custom_redirect_calls=0;server.custom_redirect_hits=0;server.custom_gateway_requests=[];server.custom_gateway_hits=0
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.load_cert_chain(str(cert),str(key));server.socket=context.wrap_socket(server.socket,server_side=True)
    thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
    base=f"https://127.0.0.1:{server.server_port}"
    def run(url,expect):
        subprocess.run([str(cli),url,expect],check=True,timeout=35)
    def dns(path,expect):
        if len(sys.argv)>=5:subprocess.run([sys.argv[4],base+path,expect],check=True,timeout=90 if expect.startswith("custom-doh") else 30)
    def watch(expect):
        if len(sys.argv)>=8:subprocess.run([sys.argv[7],base+'/fixture',expect],check=True,timeout=35)
    def metrics(expect):
        if len(sys.argv)>=7:subprocess.run([sys.argv[6],base+"/",expect],check=True,timeout=120)
    def lookup(path,expect):
        if len(sys.argv)>=6:subprocess.run([sys.argv[5],base+path,expect],check=True,timeout=30)
    def epg(path,expect):
        if len(sys.argv)>=9:subprocess.run([sys.argv[8],"--https",base+path,expect],check=True,timeout=35)
    def dpi_tls(expect):
        if len(sys.argv)>=11:subprocess.run([sys.argv[9],"--dpi-https",sys.argv[10],base+"/fixture",expect],check=True,timeout=30)
    plain=http.server.ThreadingHTTPServer(("127.0.0.1",0),EchoHeaders);plain.calls=0
    threading.Thread(target=plain.serve_forever,daemon=True).start()
    proxies={}
    def classic_server(mode):
        proxy=socketserver.ThreadingTCPServer(("127.0.0.1",0),ClassicProxy)
        proxy.daemon_threads=True;proxy.mode=mode;proxy.target_port=server.server_port;proxy.plain_port=plain.server_port;proxy.accepted=0
        if mode=="https":
            proxy_context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);proxy_context.load_cert_chain(str(cert),str(key))
            proxy.socket=proxy_context.wrap_socket(proxy.socket,server_side=True)
        threading.Thread(target=proxy.serve_forever,daemon=True).start()
        proxies[mode]=proxy
        return proxy
    def classic(mode,success,wrong=False,wrong_sni=False,down_port=None):
        if len(sys.argv)<4:return
        proxy=proxies.get(mode) or classic_server(mode)
        port=down_port or proxy.server_address[1]
        auth=("bad" if wrong else "one") if mode in ("socks4","socks4a") else ("one:wrong" if wrong else "one:two")
        uri=f"{mode}://{auth}@127.0.0.1:{port}"
        if mode=="https":uri+="?sni="+("wrong.example.com" if wrong_sni else "contour-ci.example.com")
        target_host="127.0.0.1" if mode=="socks4" or down_port else "contour-ci.example.com"
        target=f"https://{target_host}:{server.server_port}/classic-fixture"
        subprocess.run([sys.argv[2],"--classic" if success else "--classic-reject",uri,target],check=True,timeout=20)
    def native_socks(mode,kind):
        if len(sys.argv)<4:return
        proxy_mode={"noauth":"socks5-native-noauth","http":"http","http-wrong":"http","http-noauth":"http-native-noauth","https":"https","https-wrong":"https","https-wrong-sni":"https","socks4a":"socks4a","socks4a-wrong":"socks4a","socks4":"socks4"}.get(kind,"socks5")
        proxy=proxies.get(proxy_mode) or classic_server(proxy_mode)
        auth="" if kind in ("noauth","http-noauth") else "one:wrong@" if kind in ("wrong","http-wrong","https-wrong") else "bad@" if kind=="socks4a-wrong" else "one@" if kind in ("socks4","socks4a") else "one:two@"
        scheme="socks5" if proxy_mode=="socks5-native-noauth" else "http" if proxy_mode=="http-native-noauth" else proxy_mode
        uri=f"{scheme}://{auth}127.0.0.1:{proxy.server_address[1]}"
        if scheme=="https":uri+="?sni="+("wrong.example.com" if kind=="https-wrong-sni" else "contour-ci.example.com")
        name="127.0.0.1" if kind=="socks4" else "contour-ci.example.com"
        endpoint=f"https://{name}:{server.server_port}/native-socks"
        before=proxy.accepted
        subprocess.run([sys.argv[2],"--native-local-socks",uri,endpoint,mode],check=True,timeout=30)
        if mode=="success":assert proxy.accepted==before+1,"No real upstream or extra connection"
        if "wrong" in kind:assert proxy.accepted==before,"Wrong upstream auth accepted"
    def source_pair(mode,kind):
        if len(sys.argv)<4:return
        if kind=="classic":
            proxy=proxies.get("http") or classic_server("http")
            uri=f"http://one:two@127.0.0.1:{proxy.server_address[1]}"
            exe="must-not-start-xray.exe"
            endpoint=f"https://contour-ci.example.com:{server.server_port}"
        else:
            uri="direct";exe=sys.argv[3];endpoint=base
        subprocess.run([sys.argv[2],"--source-https-pair",exe,uri,endpoint,mode],check=True,timeout=60)
    def identity(path,expect):
        if len(sys.argv)<4:return
        proxy=proxies.get("http") or classic_server("http")
        uri=f"http://one:two@127.0.0.1:{proxy.server_address[1]}"
        target=f"https://contour-ci.example.com:{server.server_port}/identity-{path}"
        subprocess.run([sys.argv[2],expect,uri,target],check=True,timeout=20)
    def anonymity(exit_path,header_path,ref_path,expect,mode="http"):
        if len(sys.argv)<4:return
        proxy=proxies.get(mode) or classic_server(mode)
        uri=f"{mode}://one:two@127.0.0.1:{proxy.server_address[1]}"
        if mode=="https":uri+="?sni=contour-ci.example.com"
        exit_url=f"https://contour-ci.example.com:{server.server_port}/identity-{exit_path}"
        headers=f"http://contour-ci.example.com:{plain.server_port}/headers-{header_path}"
        reference=base+"/identity-"+ref_path
        subprocess.run([sys.argv[2],"--classic-identity",uri,exit_url,headers,reference,expect],check=True,timeout=25)
    trusted=False;h2server=None
    try:
        run(base+"/fixture","reject")
        metrics("reject")
        watch("reject")
        dpi_tls("reject")
        run(base+"/iptv","iptv-reject")
        epg("/epg","reject")
        dns("/dns","reject")
        dns("/dns-access","access-reject")
        dns("/dns-access","gateway-reject")
        dns("/dns-matrix","matrix-reject")
        dns("/dns-custom","custom-doh-reject")
        assert not server.custom_doh_requests and server.custom_redirect_calls==0 and server.custom_redirect_hits==0 and not server.custom_gateway_requests and server.custom_gateway_hits==0,"Custom untrusted TLS sent DNS"
        assert server.matrix_dns_calls==0 and server.matrix_head_calls==0 and server.matrix_switch_calls==0,"Untrusted matrix reached application endpoints"
        assert server.dns_head_calls==0 and server.dns_get_calls==0 and server.dns_access_calls==0,"Untrusted target/resolver received application request"
        lookup("/lookup","reject")
        classic("http",False);classic("https",False)
        identity("country","--classic-exit-bad")
        if len(sys.argv)>=4:subprocess.run([sys.argv[2],"--scan-controls",base,"reject"],check=True,timeout=25)
        native_socks("reject","auth")
        native_socks("reject","https")
        assert server.native_socks_calls==0,"Untrusted target reached native relay application endpoint"
        source_pair("reject","classic")
        assert server.pair_calls==0,"Untrusted TLS reached source target"
        assert server.control_calls==0,"Untrusted TLS reached control endpoint"
        assert server.identity_calls==0,"Untrusted exit endpoint received an HTTP request"
        assert server.classic_get_calls==0,"Untrusted TLS reached application endpoint"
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
        run(base+"/source-conditional","source-conditional")
        metrics("success")
        watch("success")
        dpi_tls("success")
        if len(sys.argv)>=11:assert server.dpi_content_calls==["/dpi-home","/dpi-asset","/dpi-jpeg","/dpi-home","/dpi-asset","/dpi-jpeg","/dpi-asset-wrong","/dpi-jpeg-wrong-mime","/dpi-jpeg-invalid","/dpi-empty"],server.dpi_content_calls
        if len(sys.argv)>=7:assert server.metric_calls==9 and server.metric_leaks==0,"Unexpected API request count or redirect leak"
        run(base+"/iptv","iptv")
        epg("/epg","success");epg("/epg-invalid","reject");epg("/epg-oversize","reject");epg("/cross","reject")
        run(base+"/fixture","iptv-reject")
        run(base+"/oversize","iptv-reject")
        if len(sys.argv)>=4:
            subprocess.run([sys.argv[2],sys.argv[3],"--https",base+"/fixture"],check=True,timeout=30)
        if len(sys.argv)>=4:
            subprocess.run([sys.argv[2],"--scan-controls",base,"success"],check=True,timeout=30)
            assert server.control_calls==12,"Direct and route control count/mask/redirect/cancellation mismatch"
            source_pair("success","classic");assert server.pair_calls==5,"Classic source pair short-circuit or fallback mismatch"
            source_pair("success","core");assert server.pair_calls==10,"Core source pair short-circuit or fallback mismatch"
            proxy=proxies.get("http") or classic_server("http")
            server.incremental_seen=pathlib.Path(tmp)/"source-incremental-seen";server.incremental_release=pathlib.Path(tmp)/"source-incremental-release"
            subprocess.run([sys.argv[2],"--source-incremental-cancel","must-not-start-xray.exe",f"http://one:two@127.0.0.1:{proxy.server_address[1]}",f"https://contour-ci.example.com:{server.server_port}",str(server.incremental_seen),str(server.incremental_release)],check=True,timeout=25)
            assert server.incremental_gate_calls==1 and server.pair_calls==10,"Incremental cancellation exact owned request/no fallback mismatch"
            native_socks("success","auth");native_socks("success","noauth");native_socks("reject","wrong")
            assert server.native_socks_calls==2,"Native local relay actual target requests mismatch"
            native_socks("success","http");native_socks("success","http-noauth");native_socks("reject","http-wrong")
            native_socks("success","socks4a");native_socks("reject","socks4a-wrong")
            native_socks("success","socks4")
            assert server.native_socks_calls==6,"Native HTTP CONNECT and SOCKS4/4a actual target requests mismatch"
            native_socks("success","https");native_socks("reject","https-wrong");native_socks("reject","https-wrong-sni")
            assert server.native_socks_calls==7,"Native HTTPS proxy nested TLS target request mismatch"
            for mode in ("http","https","socks4","socks4a","socks5"):
                prior=proxies[mode].accepted if mode in proxies else 0
                classic(mode,True)
                assert proxies[mode].accepted==prior+1,f"Missing actual {mode} CONNECT"
            assert server.classic_get_calls==5,"Native classic requests incorrect"
            identity("country","--classic-exit");identity("unknown","--classic-exit-unknown")
            identity("bad","--classic-exit-bad");identity("mime","--classic-exit-bad")
            assert server.identity_calls==4,"Exit observation did not use actual HTTPS proxy requests"
            anonymity("country","elite","reference","elite")
            anonymity("country","anonymous","reference","anonymous")
            anonymity("country","transparent","reference","transparent")
            anonymity("country","bad","reference","unknown")
            anonymity("country","no-marker","reference","unknown")
            anonymity("country","elite","reference-v6","unknown")
            anonymity("same","elite","reference","transparent")
            anonymity("country","elite","reference","elite","socks5")
            assert plain.calls==7 and server.identity_calls==20,"Native identity requests or same-IP short-circuit incorrect"
            for mode in ("http","https","socks4","socks4a","socks5"):classic(mode,False,wrong=True)
            classic("https",False,wrong_sni=True)
            closed=proxies["http"];port=closed.server_address[1];closed.shutdown();closed.server_close()
            classic("http",False,down_port=port)
            del proxies["http"]
            assert server.classic_get_calls==5,"Classic negative request bypassed proxy"
        lookup("/lookup","ip")
        lookup("/lookup-rdap","rdap")
        lookup("/lookup-redirect","redirect")
        for path in ("/lookup-html","/lookup-bad","/lookup-big","/lookup-depth"):lookup(path,"reject")
        dns("/dns","answered")
        dns("/dns-access","access")
        if len(sys.argv)>=5:assert server.dns_head_calls==1,"Expected exactly one HEAD to the address actually returned by DoH"
        dns("/dns-access","gateway")
        dns("/dns-matrix","matrix")
        dns("/dns-custom","custom-doh")
        if len(sys.argv)>=5:assert server.custom_doh_requests==[1,28] and server.custom_redirect_calls==1 and server.custom_redirect_hits==0 and server.custom_gateway_requests==[1] and server.custom_gateway_hits==1,"Custom DoH exact HTTPS path/name and no redirect: "+str((server.custom_doh_requests,server.custom_redirect_calls,server.custom_redirect_hits))
        if len(sys.argv)>=5:assert server.matrix_dns_calls==13 and server.matrix_head_calls==6 and server.matrix_switch_calls==2,"Matrix per-target DNS and HTTPS counts differed"
        if len(sys.argv)>=5:assert server.dns_head_calls==2 and server.dns_get_calls==1 and server.dns_access_calls==3,"Native gateway target/DNS request counts differed"
        if len(sys.argv)>=5:
            h2server=socketserver.ThreadingTCPServer(("127.0.0.1",0),H2Handler);h2server.daemon_threads=True;h2server.probes=0
            h2context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);h2context.load_cert_chain(str(cert),str(key));h2context.set_alpn_protocols(["h2"])
            h2server.socket=h2context.wrap_socket(h2server.socket,server_side=True)
            threading.Thread(target=h2server.serve_forever,daemon=True).start()
            subprocess.run([sys.argv[4],f"https://127.0.0.1:{h2server.server_address[1]}/dns-h2","answered_h2"],check=True,timeout=30)
            assert h2server.probes==2,"Expected both A and AAAA via real TLS HTTP/2"
            print("PASS real HTTP/2 ALPN native WinHTTP A and AAAA DoH")
        dns("/dns-other","no_address")
        dns("/dns-nx","dns_error")
        for path in ("/dns-bad-id","/dns-html","/dns-http-error","/dns-http-403","/dns-http-429","/dns-redirect"):dns(path,"reject")
        if len(sys.argv)>=5:
            with socket.socket(socket.AF_INET,socket.SOCK_STREAM) as refused:
                refused.bind(("127.0.0.1",0)) # reserve but do not listen: exact owned refused endpoint
                subprocess.run([sys.argv[4],base+"/dns","availability-control",f"https://127.0.0.1:{refused.getsockname()[1]}/dns"],check=True,timeout=90)
        run(base+"/redirect","success")
        run(base+"/cross","reject")
        run(base+"/oversize","reject")
        run(base+"/missing","reject")
        run("http://127.0.0.1:"+str(server.server_port)+"/fixture","reject")
    finally:
        for proxy in proxies.values():proxy.shutdown();proxy.server_close()
        plain.shutdown();plain.server_close()
        if h2server is not None:h2server.shutdown();h2server.server_close()
        if trusted:subprocess.run(["certutil","-delstore","Root",thumb],check=True,timeout=15)
        server.shutdown();server.server_close()
print("HTTPS subscription fixture passed (certificate removed)")
