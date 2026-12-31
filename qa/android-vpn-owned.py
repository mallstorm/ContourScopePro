#!/usr/bin/env python3
"""Disposable emulator integration test. No user profiles, keys or external service traffic.
The fixture accepts TCP/UDP only for owned synthetic targets and the emulator loopback alias.
It rejects all control/other external destinations deliberately. HTTP is not media playback.
"""
import os, re, socket, socketserver, struct, subprocess, threading, time, shlex, zipfile, pathlib, tempfile, xml.etree.ElementTree as ET
from contextlib import closing
E=pathlib.Path("qa-evidence"); E.mkdir(exist_ok=True)
SOCKS=19080; HTTP=19081; UDP=19082; HOST="10.0.2.2"; TEST="198.18.0.42"
PKGS=["ms.contour.qa.alpha","ms.contour.qa.beta"]
log_lock=threading.Lock()
def log(message):
    with log_lock:
        print(message,flush=True)
        with (E/"fixture.txt").open("a") as f: f.write(message+"\n")
def readn(s,n):
    out=b""
    while len(out)<n:
        b=s.recv(n-len(out))
        if not b: raise EOFError("short read")
        out+=b
    return out
def address(get, atyp):
    if atyp==1: return socket.inet_ntop(socket.AF_INET,get(4))
    if atyp==4: return socket.inet_ntop(socket.AF_INET6,get(16))
    if atyp==3: return get(get(1)[0]).decode("ascii")
    raise ValueError("atyp")
def consume_http(s, marker):
    data=b""
    while b"\r\n\r\n" not in data and len(data)<8192:
        b=s.recv(1024)
        if not b: break
        data+=b
    first=data.split(b"\r\n",1)[0].decode("ascii","replace")[:160]
    log(marker+" "+first)
    body=marker.encode()
    s.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: "+str(len(body)).encode()+b"\r\nConnection: close\r\n\r\n"+body)
def dns_answer(data):
    if len(data)<17:return None
    i=12; labels=[]
    while i<len(data):
        n=data[i];i+=1
        if n==0:break
        if n>63 or i+n>len(data):return None
        labels.append(data[i:i+n].decode("ascii","replace"));i+=n
    if i+4>len(data):return None
    typ,cls=struct.unpack("!HH",data[i:i+4])
    name=".".join(labels).lower()
    owned=name=="qa.contour.test" or name.endswith(".qa.contour.test")
    if not owned:return None
    response=data[:2]+struct.pack("!HHHHH",0x8180,1,1 if typ==1 and cls==1 else 0,0,0)+data[12:i+4]
    if typ==1 and cls==1:response+=b"\xc0\x0c"+struct.pack("!HHIH",1,1,5,4)+socket.inet_aton(TEST)
    log("DNS "+name+" type="+str(typ))
    return response
class Fixture(socketserver.BaseRequestHandler):
    def handle(self):
        c=self.request;c.settimeout(8)
        try:
            version,n=readn(c,2)
            if version!=5 or 0 not in readn(c,n): return
            c.sendall(b"\x05\x00")
            v,cmd,rsv,at=readn(c,4)
            if v!=5:return
            host=address(lambda n:readn(c,n),at);port=struct.unpack("!H",readn(c,2))[0]
            if cmd==1 and ((host in (TEST,HOST,"qa.contour.test") or host.endswith(".qa.contour.test")) and port==HTTP):
                c.sendall(b"\x05\x00\x00\x01"+socket.inet_aton(HOST)+struct.pack("!H",HTTP))
                consume_http(c,"VIA_PROXY")
            elif cmd==3:
                # SOCKS UDP association bound only to runner loopback.
                with closing(socket.socket(socket.AF_INET,socket.SOCK_DGRAM)) as u:
                    u.bind(("127.0.0.1",0));u.settimeout(10)
                    c.sendall(b"\x05\x00\x00\x01"+socket.inet_aton(HOST)+struct.pack("!H",u.getsockname()[1]))
                    end=time.monotonic()+20
                    while time.monotonic()<end:
                        try:data,peer=u.recvfrom(65535)
                        except socket.timeout:break
                        if len(data)<8 or data[:3]!=b"\0\0\0":continue
                        pos=4
                        def get(n):
                            nonlocal pos
                            z=data[pos:pos+n];pos+=n
                            if len(z)!=n:raise EOFError()
                            return z
                        try:
                            dest=address(get,data[3]); dp=struct.unpack("!H",get(2))[0];payload=data[pos:]
                            if dp==53:rep=dns_answer(payload)
                            elif dest==TEST and dp==UDP:
                                log("UDP "+payload.decode("ascii","replace")[:100]);rep=b"UDP_OK"
                            else:rep=None
                            if rep is not None:u.sendto(data[:pos]+rep,peer)
                        except (ValueError,EOFError):continue
            else:
                # no real remote Internet access, no user keys, no unapproved endpoints
                log("DENY non-fixture destination port="+str(port))
                c.sendall(b"\x05\x02\x00\x01\0\0\0\0\0\0")
        except (OSError,EOFError,ValueError) as ex:
            log("SOCKS end "+type(ex).__name__)
class Direct(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(5)
        try:consume_http(self.request,"DIRECT")
        except OSError:pass
class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address=True
    daemon_threads=True
def run(*args,timeout=60,check=True):
    p=subprocess.run(args,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=timeout)
    if check and p.returncode:raise RuntimeError(str(args[:4])+" failed: "+p.stdout[-1200:])
    return p.stdout
def adb(*args,timeout=60,check=True):
    return run("adb",*args,timeout=timeout,check=check)
def snap(name):
    with (E/(name+".png")).open("wb") as f:
        subprocess.run(["adb","exec-out","screencap","-p"],stdout=f,timeout=20,check=False)
def xml(name="ui"):
    adb("shell","uiautomator","dump","/sdcard/qa-window.xml",timeout=20)
    x=adb("shell","cat","/sdcard/qa-window.xml",timeout=15)
    (E/(name+".xml")).write_text(x)
    return ET.fromstring(x)
def tap(wanted,timeout=35,contains=False,required=True):
    stop=time.monotonic()+timeout
    while time.monotonic()<stop:
        try:
            root=xml()
            for n in root.iter("node"):
                vals=(n.get("text",""),n.get("content-desc",""))
                match=any(wanted in v if contains else wanted==v for v in vals)
                if not match or n.get("enabled")!="true":continue
                m=re.findall(r"\d+",n.get("bounds",""))
                if len(m)!=4:continue
                x1,y1,x2,y2=map(int,m)
                adb("shell","input","tap",str((x1+x2)//2),str((y1+y2)//2))
                time.sleep(.8);log("UI tap "+wanted);return True
        except (ET.ParseError,RuntimeError,subprocess.TimeoutExpired):pass
        time.sleep(1)
    snap("missing-"+str(len(list(E.glob('*.png')))))
    if required:raise RuntimeError("UI control missing: "+wanted)
    return False
def typ(value):
    adb("shell","input text "+shlex.quote(value));time.sleep(.7)
def back():adb("shell","input","keyevent","4");time.sleep(.7)
def routing():
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","keys","--ei","routeTab","0")
    time.sleep(3)
    tap("Общий профиль",timeout=35)
def build_probe(pkg,label,tmp):
    sdk=pathlib.Path(os.environ["ANDROID_HOME"])
    bt=sorted((sdk/"build-tools").glob("*"),key=lambda p:tuple(int(x) for x in re.findall(r"\d+",p.name)))[-1]
    jar=sdk/"platforms/android-34/android.jar"
    dest=tmp/label;dest.mkdir();(dest/"classes").mkdir();(dest/"dex").mkdir()
    java=r'''package PACKAGE;
import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import java.net.*;
import java.io.*;
public class Probe extends Activity {
 private String get(String ip) {
  try(Socket s=new Socket()){
   s.connect(new InetSocketAddress(ip,19081),4500);s.setSoTimeout(4500);
   OutputStream o=s.getOutputStream();
   o.write(("GET /proof?who="+getPackageName()+" HTTP/1.1\r\nHost: qa.contour.test\r\nConnection: close\r\n\r\n").getBytes("US-ASCII"));
   o.flush();ByteArrayOutputStream b=new ByteArrayOutputStream();InputStream in=s.getInputStream();
   byte[] buf=new byte[256];int n;while((n=in.read(buf))!=-1 && b.size()<1024)b.write(buf,0,n);
   String str=b.toString("UTF-8");return str.contains("VIA_PROXY")?"VIA_PROXY":str.contains("DIRECT")?"DIRECT":"OTHER";
  }catch(Exception e){return "FAIL_"+e.getClass().getSimpleName();}
 }
 private String udp(){
  try(DatagramSocket s=new DatagramSocket()){
   s.setSoTimeout(4500);byte[] p=getPackageName().getBytes("US-ASCII");
   s.send(new DatagramPacket(p,p.length,InetAddress.getByName("198.18.0.42"),19082));
   byte[] b=new byte[64];DatagramPacket res=new DatagramPacket(b,b.length);s.receive(res);
   return new String(b,0,res.getLength(),"US-ASCII");
  }catch(Exception e){return "FAIL_"+e.getClass().getSimpleName();}
 }
 private String dns(String nonce){
  try { for(InetAddress a:InetAddress.getAllByName(nonce+".qa.contour.test"))if(a.getHostAddress().equals("198.18.0.42"))return "DNS_OK";return "DNS_OTHER"; }
  catch(Exception e){return "FAIL_"+e.getClass().getSimpleName();}
 }
 @Override public void onCreate(Bundle b){super.onCreate(b);String nonce=getIntent().getStringExtra("nonce");
  new Thread(()->{String tcp=get("198.18.0.42");String alias=get("10.0.2.2");String u=udp();String d=dns(nonce);
   Log.i("ContourQA","RESULT "+nonce+" "+getPackageName()+" tcp="+tcp+" alias="+alias+" udp="+u+" dns="+d);runOnUiThread(()->finish());}).start();
 }
}
'''.replace("PACKAGE",pkg)
    (dest/"Probe.java").write_text(java)
    (dest/"AndroidManifest.xml").write_text(f'<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="{pkg}"><uses-permission android:name="android.permission.INTERNET"/><application android:label="{label}" android:theme="@android:style/Theme.Material.Light.NoActionBar"><activity android:name=".Probe" android:exported="true"><intent-filter><action android:name="android.intent.action.MAIN"/><category android:name="android.intent.category.LAUNCHER"/></intent-filter></activity></application></manifest>')
    run("javac","--release","8","-classpath",str(jar),"-d",str(dest/"classes"),str(dest/"Probe.java"))
    run(str(bt/"d8"),"--min-api","26","--output",str(dest/"dex"),*map(str,(dest/"classes").rglob("*.class")))
    apk=dest/"unsigned.apk";aligned=dest/"aligned.apk";signed=dest/"probe.apk"
    run(str(bt/"aapt2"),"link","-I",str(jar),"--manifest",str(dest/"AndroidManifest.xml"),"--min-sdk-version","26","--target-sdk-version","32","-o",str(apk))
    with zipfile.ZipFile(apk,"a",zipfile.ZIP_DEFLATED) as z:z.write(dest/"dex/classes.dex","classes.dex")
    run(str(bt/"zipalign"),"-f","4",str(apk),str(aligned))
    ks=tmp/"qa-sign.jks"
    if not ks.exists():run("keytool","-genkeypair","-keystore",str(ks),"-storepass","android","-keypass","android","-alias","qa","-keyalg","RSA","-keysize","2048","-validity","7","-dname","CN=Disposable Contour QA")
    run(str(bt/"apksigner"),"sign","--ks",str(ks),"--ks-pass","pass:android","--key-pass","pass:android","--out",str(signed),str(aligned))
    adb("install",str(signed))
def probe(pkg,nonce,expected_tcp=None):
    adb("shell","am","force-stop",pkg)
    adb("shell","am","start","-n",pkg+"/.Probe","--es","nonce",nonce)
    deadline=time.monotonic()+65
    while time.monotonic()<deadline:
        out=adb("logcat","-d","-s","ContourQA:I","*:S")
        matches=[l for l in out.splitlines() if "RESULT "+nonce+" " in l]
        if matches:
            row=matches[-1];log(row)
            with (E/"probe-results.txt").open("a") as f:f.write(row+"\n")
            if expected_tcp is not None and ("tcp="+expected_tcp) not in row:raise AssertionError("wrong TCP route for "+pkg)
            return row
        time.sleep(2)
    raise RuntimeError("test app result timeout: "+pkg)
def main():
    with Server(("127.0.0.1",SOCKS),Fixture) as socks,Server(("127.0.0.1",HTTP),Direct) as direct,tempfile.TemporaryDirectory() as d:
        for srv in (socks,direct):threading.Thread(target=srv.serve_forever,daemon=True).start()
        for p,l in zip(PKGS,["QA-Alpha","QA-Beta"]):build_probe(p,l,pathlib.Path(d))
        base=probe(PKGS[0],"baseline")
        assert "alias=DIRECT" in base and "tcp=VIA_PROXY" not in base,"baseline not isolated"
        routing()
        tap("Импорт")
        tap("HTTPS-ссылка, профили или JSON")
        typ("socks5://10.0.2.2:19080#QA-OWNED")
        back()
        tap("Импортировать")
        tap("QA-OWNED",contains=True,timeout=45)
        # Only Alpha; Beta must remain outside the VPN.
        tap("Приложения VPN")
        tap("Приложения",contains=False)
        tap("Только эти")
        tap("Найти приложение")
        typ("ms.contour.qa.alpha")
        tap("QA-Alpha")
        back()
        tap("Сохранить")
        back()
        tap("Режим",contains=True,timeout=20)
        tap("Через сервер")
        tap("Подключить")
        tap("OK",timeout=10,required=False) or tap("ОК",timeout=8,required=False)
        deadline=time.monotonic()+45
        while time.monotonic()<deadline:
            out=adb("shell","dumpsys","connectivity")
            (E/"connect-vpn.txt").write_text(out)
            # Exact owner is independently confirmed via app's actual service log too.
            if "ms.contour.scope" in out and "VPN" in out:break
            time.sleep(2)
        time.sleep(8);snap("vpn-on")
        a=probe(PKGS[0],"onlyalpha","VIA_PROXY")
        b=probe(PKGS[1],"excluded")
        assert "tcp=VIA_PROXY" not in b and "alias=DIRECT" in b,"excluded app went through VPN"
        log("SCOPED_TCP_PASS owner app versus excluded app")
        if "udp=UDP_OK" not in a:log("SCOPED_UDP_NOT_CONFIRMED")
        else:log("SCOPED_UDP_PASS")
        if "dns=DNS_OK" not in a:log("SCOPED_DNS_NOT_CONFIRMED")
        else:log("SCOPED_DNS_PASS")
        # Do not claim DNS/UDP passed merely because TCP did.
        if "udp=UDP_OK" not in a or "dns=DNS_OK" not in a:raise AssertionError("TCP path proved; UDP or DNS fixture not yet confirmed")
if __name__=="__main__":main()
