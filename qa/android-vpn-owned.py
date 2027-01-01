#!/usr/bin/env python3
"""Disposable emulator integration test. No user profiles, keys or external service traffic.
The fixture accepts TCP/UDP only for owned synthetic targets and the emulator loopback alias.
It rejects all control/other external destinations deliberately. HTTP is not media playback.
"""
import os, re, ssl, hashlib, socket, socketserver, struct, subprocess, threading, time, shlex, zipfile, pathlib, tempfile, xml.etree.ElementTree as ET
from contextlib import closing
E=pathlib.Path("qa-evidence"); E.mkdir(exist_ok=True)
SOCKS=19080; HTTP=19081; UDP=19082; TLS=19083; TEST6="2001:db8::42"; TLS_CTX=None; HOST="10.0.2.2"; TEST="198.18.0.42"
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
            if cmd==1 and ((host in (TEST,TEST6,HOST,"qa.contour.test") or host.endswith(".qa.contour.test")) and port in (HTTP,TLS)):
                c.sendall(b"\x05\x00\x00\x01"+socket.inet_aton(HOST)+struct.pack("!H",HTTP))
                if port==TLS:
                    with TLS_CTX.wrap_socket(c,server_side=True) as tls:consume_http(tls,"VIA_PROXY")
                else:consume_http(c,"VIA_PROXY")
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
class DirectTls(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(5)
        try:
            with TLS_CTX.wrap_socket(self.request,server_side=True) as tls:consume_http(tls,"DIRECT")
        except (OSError,ssl.SSLError):pass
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
def tap(wanted,timeout=35,contains=False,required=True,last=False):
    stop=time.monotonic()+timeout
    while time.monotonic()<stop:
        try:
            root=xml()
            for n in list(root.iter("node"))[::(-1 if last else 1)]:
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
def tap_edit(index,count):
    nodes=[n for n in xml().iter("node") if n.get("class")=="android.widget.EditText" and n.get("enabled")=="true"]
    if len(nodes)!=count:raise RuntimeError("Unexpected edit field count: "+str(len(nodes)))
    x1,y1,x2,y2=map(int,re.findall(r"\d+",nodes[index].get("bounds")))
    adb("shell","input","tap",str((x1+x2)//2),str((y1+y2)//2));time.sleep(.8)
def typ(value):
    adb("shell","input text "+shlex.quote(value));time.sleep(.7)
def back():adb("shell","input","keyevent","4");time.sleep(.7)
def hide_keyboard():
    info=adb("shell","dumpsys input_method",check=False)
    if "mInputShown=true" in info or "mIsInputViewShown=true" in info:back()
def routing():
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","keys","--ei","routeTab","0")
    time.sleep(3)
    tap("Общий профиль",timeout=35)
def build_probe(pkg,label,tmp,cert_pin):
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
import java.security.MessageDigest;
import java.security.cert.X509Certificate;
import javax.net.ssl.*;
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
 private String tls(String ip) {
  try {
   TrustManager[] trust = {new X509TrustManager(){
    public X509Certificate[] getAcceptedIssuers(){return new X509Certificate[0];}
    public void checkClientTrusted(X509Certificate[] c,String a)throws java.security.cert.CertificateException {throw new java.security.cert.CertificateException();}
    public void checkServerTrusted(X509Certificate[] c,String a)throws java.security.cert.CertificateException{
     try{StringBuilder h=new StringBuilder();for(byte b:MessageDigest.getInstance("SHA-256").digest(c[0].getEncoded()))h.append(String.format("%02x",b&255));
      if(!h.toString().equals("CERTPIN"))throw new java.security.cert.CertificateException("wrong fixture certificate");
      c[0].checkValidity();
     }catch(Exception e){throw new java.security.cert.CertificateException(e);}
    }
   }};
   SSLContext ctx=SSLContext.getInstance("TLS");ctx.init(null,trust,null);
   try(Socket raw=new Socket()){
    raw.connect(new InetSocketAddress(ip,19083),4500);raw.setSoTimeout(4500);
    try(SSLSocket s=(SSLSocket)ctx.getSocketFactory().createSocket(raw,"qa.contour.test",19083,true)){
     s.startHandshake();s.getOutputStream().write(("GET /tls?who="+getPackageName()+" HTTP/1.1\r\nHost: qa.contour.test\r\nConnection: close\r\n\r\n").getBytes("US-ASCII"));s.getOutputStream().flush();
     ByteArrayOutputStream b=new ByteArrayOutputStream();byte[] buf=new byte[256];int n;while((n=s.getInputStream().read(buf))!=-1&&b.size()<1024)b.write(buf,0,n);
     String str=b.toString("UTF-8");return str.contains("VIA_PROXY")?"VIA_PROXY":str.contains("DIRECT")?"DIRECT":"OTHER";
    }
   }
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
 private String localSocks(){
  try(Socket s=new Socket(new Proxy(Proxy.Type.SOCKS,new InetSocketAddress("127.0.0.1",1080)))){
   s.connect(new InetSocketAddress("10.0.2.2",19081),4500);s.setSoTimeout(4500);
   s.getOutputStream().write(("GET /dpi?who="+getPackageName()+" HTTP/1.1\r\nHost: qa.contour.test\r\nConnection: close\r\n\r\n").getBytes("US-ASCII"));
   s.getOutputStream().flush();ByteArrayOutputStream b=new ByteArrayOutputStream();
   byte[] buf=new byte[256];int n;while((n=s.getInputStream().read(buf))!=-1&&b.size()<1024)b.write(buf,0,n);
   return b.toString("UTF-8").contains("DIRECT")?"LOCAL_SOCKS_OK":"OTHER";
  }catch(Exception e){return "FAIL_"+e.getClass().getSimpleName();}
 }
 @Override public void onCreate(Bundle b){super.onCreate(b);String nonce=getIntent().getStringExtra("nonce");
  new Thread(()->{String tcp=get("198.18.0.42");String alias=get("10.0.2.2");String u=udp();String d=dns(nonce);String l=nonce.startsWith("dpi")?localSocks():"NA";String tlsResult=tls("198.18.0.42");String tlsAlias=tls("10.0.2.2");String ipv6=get("2001:db8::42");
   Log.i("ContourQA","RESULT "+nonce+" "+getPackageName()+" tcp="+tcp+" alias="+alias+" udp="+u+" dns="+d+" localSocks="+l+" tls="+tlsResult+" tlsAlias="+tlsAlias+" ipv6="+ipv6);runOnUiThread(()->finish());}).start();
 }
}
'''.replace("PACKAGE",pkg).replace("CERTPIN",cert_pin)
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
    deadline=time.monotonic()+85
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

def tap_scroll(wanted,contains=False):
    if tap(wanted,timeout=3,contains=contains,required=False):return
    size=adb("shell","wm size")
    sizes=re.findall(r"(\d+)x(\d+)",size);w,h=map(int,sizes[-1])
    for dy in (1,1,1,1,-1,-1,-1,-1):
        a,b=(int(h*.78),int(h*.32)) if dy==1 else (int(h*.32),int(h*.78))
        adb("shell","input","swipe",str(w//2),str(a),str(w//2),str(b),"500")
        if tap(wanted,timeout=3,contains=contains,required=False):return
    raise RuntimeError("UI control not reachable: "+wanted)
def wait_visible(text, timeout=35):
    end=time.monotonic()+timeout
    while time.monotonic()<end:
        try:
            root=xml()
            if any(text==n.get("text") for n in root.iter("node")):return True
        except (RuntimeError,ET.ParseError,subprocess.TimeoutExpired):pass
        time.sleep(1)
    return False
def status(label):
    out=adb("shell","dumpsys connectivity")
    (E/(label+"-connectivity.txt")).write_text(out)
    (E/(label+"-package-uids.txt")).write_text(adb("shell","pm","list","packages","-U",check=False))
    try:xml(label+"-ui")
    except Exception:pass
    logcat=adb("logcat","-d","-s","ContourQA:I","VpnDiagnostics:V","*:S",check=False)
    (E/(label+"-filteredlog.txt")).write_text(logcat)
    snap(label)
def dashboard():
    routing()
    # Main activity route may restore an existing settings page. Expected top selector appears.
def stop():
    dashboard()
    if tap("Отключить",timeout=5,required=False):
        if not wait_visible("Подключить",25):raise RuntimeError("VPN did not stop")
    elif tap("Отмена",timeout=2,required=False):
        if not wait_visible("Подключить",25):raise RuntimeError("pending VPN did not stop")
def choose_mode(label):
    tap("Режим",contains=True,timeout=15);tap(label)
def start(label,mode):
    choose_mode(mode);tap("Подключить")
    # The OS consent is only approved in this disposable test user.
    tap("OK",timeout=5,required=False) or tap("ОК",timeout=5,required=False)
    if not wait_visible("Отключить",45):
        status(label+"-not-active")
        raise RuntimeError("VPN mode did not report active")
    time.sleep(5);status(label+"-active")
def import_profile(uri,name):
    tap("Импорт");tap("HTTPS-ссылка, профили или файл конфигурации");typ(uri);hide_keyboard()
    tap_scroll("Импортировать");tap(name,contains=True,timeout=45)
def choose_scope(mode,toggles=()):
    tap("Приложения VPN");tap("Приложения")
    tap(mode)
    if mode!="Все" and toggles:
        tap("Найти приложение");typ("ms.contour.qa.")
        for label in toggles:tap(label)
    if mode!="Все":hide_keyboard()
    tap("Сохранить");back()
    if not wait_visible("Подключить",8):dashboard()
def verdict(mode,detail):
    log("MATRIX "+mode+" "+detail)
    with (E/"matrix.txt").open("a") as f:f.write(mode+"\t"+detail+"\n")
def server_case(name,scope,wanted,toggles=()):
    stop();choose_scope(scope,toggles);start(name,"Через сервер")
    rows=[]
    for i,pkg in enumerate(PKGS):rows.append(probe(pkg,name+str(i)))
    good=True
    for i,row in enumerate(rows):
        selected=i in wanted
        tcp=("tcp=VIA_PROXY" in row)==selected
        udp=("udp=UDP_OK" in row)==selected
        dns=("dns=DNS_OK" in row)==selected
        verdict(name+":"+PKGS[i],f"expected={'VPN' if selected else 'DIRECT'} tcp={'PASS' if tcp else 'FAIL'} udp={'PASS' if udp else 'FAIL'} dns={'PASS' if dns else 'FAIL'}")
        tls=("tls=VIA_PROXY" in row)==selected
        verdict(name+":"+PKGS[i],f"TLS={'PASS' if tls else 'FAIL'} IPv6 observed="+re.search(r"ipv6=(\S+)",row).group(1))
        good=good and tcp and udp and dns and tls
        if not selected and "alias=DIRECT" not in row:good=False
    status(name+"-after")
    verdict(name,"PASS" if good else "FAIL")
    return good
def local_case():
    stop();choose_scope("Все");start("local","Без сервера")
    rows=[probe(p,"local"+str(i)) for i,p in enumerate(PKGS)]
    ok=all("alias=DIRECT" in r and "tcp=VIA_PROXY" not in r for r in rows)
    status("local-after");verdict("LOCAL","DIRECT transport PASS; TUN owner/counters in evidence" if ok else "FAIL")
    return ok
def hosts_case():
    stop();choose_scope("Все")
    tap("Режим",contains=True);tap("Свои адреса",last=True)
    tap("Добавить правило")
    tap_edit(0,3);typ("hosts.qa.contour.test");hide_keyboard()
    tap_edit(1,3);typ(TEST);hide_keyboard();tap("Сохранить и применить")
    status("hosts-rule-saved")
    dashboard();start("hosts","Свои адреса")
    row=probe(PKGS[0],"hosts")
    ok="dns=DNS_OK" in row and "alias=DIRECT" in row and "tcp=VIA_PROXY" not in row
    status("hosts-after");verdict("HOSTS","DNS override and direct TCP PASS" if ok else "FAIL")
    return ok
def singbox_case(tmp):
    stop();choose_scope("Все")
    executable=os.environ.get("QA_SINGBOX")
    if not executable:raise RuntimeError("QA server binary unavailable")
    key=tmp/"qa-tls.key";crt=tmp/"qa-tls.crt"
    run("openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=qa.contour.test","-keyout",str(key),"-out",str(crt))
    import json,secrets
    password=secrets.token_hex(16)
    cfg=tmp/"anytls.json"
    cfg.write_text(json.dumps({"log":{"level":"warn"},"inbounds":[{"type":"anytls","tag":"own-test","listen":"127.0.0.1","listen_port":19084,"users":[{"name":"disposable","password":password}],"tls":{"enabled":True,"certificate_path":str(crt),"key_path":str(key)}}],"outbounds":[{"type":"socks","tag":"only-owned-fixture","server":"127.0.0.1","server_port":SOCKS,"version":"5"}],"route":{"final":"only-owned-fixture"}}))
    run(executable,"check","-c",str(cfg))
    with (E/"anytls-server.txt").open("w") as f:
        server=subprocess.Popen([executable,"run","-c",str(cfg)],stdout=f,stderr=subprocess.STDOUT)
        try:
            for _ in range(20):
                try:
                    with socket.create_connection(("127.0.0.1",19084),.2):break
                except OSError:time.sleep(.3)
            else:raise RuntimeError("local AnyTLS server failed")
            # Explicit insecure only for this disposable local self-signed fixture; no shipping policy change.
            import_profile("anytls://"+password+"@10.0.2.2:19084?insecure=1#QA-ANYTLS","QA-ANYTLS")
            start("singbox","sing-box")
            rows=[probe(p,"singbox"+str(i)) for i,p in enumerate(PKGS)]
            ok=all("tcp=VIA_PROXY" in r for r in rows)
            for i,r in enumerate(rows):verdict("SINGBOX:"+PKGS[i],"tcp="+str("tcp=VIA_PROXY" in r)+" udp="+str("udp=UDP_OK" in r)+" dns="+str("dns=DNS_OK" in r))
            status("singbox-after");verdict("SINGBOX","TCP PASS" if ok else "TCP FAIL")
            return ok
        finally:
            try:stop()
            except Exception:pass
            server.terminate()
            try:server.wait(3)
            except subprocess.TimeoutExpired:server.kill()
def dpi_proxy_case():
    stop()
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","dpi")
    time.sleep(3)
    tap_scroll("Прокси без VPN");tap_scroll("Запустить")
    if not wait_visible("Остановить",30):
        status("dpi-proxy-not-active");raise RuntimeError("DPI native proxy not active")
    row=probe(PKGS[0],"dpi-proxy")
    ok="localSocks=LOCAL_SOCKS_OK" in row and "alias=DIRECT" in row
    status("dpi-proxy-after")
    # Standalone local proxy must not implicitly put ordinary application sockets into VPN.
    verdict("DPI_PROXY","local explicit SOCKS and direct alias PASS" if ok else "FAIL")
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","dpi")
    tap("Остановить",timeout=12)
    return ok
def dpi_vpn_case(name,title,selected,toggles=()):
    stop()
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","dpi")
    time.sleep(2)
    if tap("Остановить",timeout=3,required=False):time.sleep(2)
    tap_scroll(title)
    if toggles:
        tap("Приложения");tap("Поиск");typ("ms.contour.qa.")
        for app in toggles:tap(app)
        hide_keyboard();tap("Старт")
    tap_scroll("Запустить")
    tap("OK",timeout=5,required=False) or tap("ОК",timeout=4,required=False)
    if not wait_visible("Остановить",30):
        status(name+"-not-active");raise RuntimeError("DPI VPN native process did not activate")
    status(name+"-active")
    rows=[probe(pkg,name+str(i)) for i,pkg in enumerate(PKGS)]
    status(name+"-after")
    uids=adb("shell","pm","list","packages","-U")
    probe_uids=[int(re.search(r"package:"+re.escape(pkg)+r" uid:(\d+)",uids).group(1)) for pkg in PKGS]
    scope_text=(E/(name+"-active-connectivity.txt")).read_text()
    vpn_lines=[line for line in scope_text.splitlines() if "ni{VPN CONNECTED" in line and "Обход DPI" in line]
    ranges=re.search(r"Uids: <\{([^}]+)\}>",vpn_lines[0]).group(1) if len(vpn_lines)==1 else ""
    bounds=[tuple(map(int,seg.strip().split("-"))) for seg in ranges.split(",") if re.fullmatch(r"\s*\d+-\d+\s*",seg)]
    observed=[i for i,uid in enumerate(probe_uids) if any(lo<=uid<=hi for lo,hi in bounds)]
    scope_ok=bool(bounds) and observed==selected
    verdict(name+"-SCOPE",f"expected={selected} observed={observed} uids={probe_uids} {'PASS' if scope_ok else 'FAIL'}")
    # Direct endpoint traffic by itself cannot establish bypass vs in-TUN for a direct DPI route.
    # Persist OS UID-range/network and app state, label transport only; no invented scope proof.
    ok=all("alias=DIRECT" in row and "tcp=VIA_PROXY" not in row for row in rows)
    verdict(name,("DIRECT transport reachable; UID scope independently recorded" if ok else "DIRECT transport failed")+" expected VPN indices="+str(selected))
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","dpi")
    tap_scroll("Остановить")
    return ok and scope_ok  # Android UID ranges verify scope; no claim of public bypass or unsupported transports
def cards_case():
    stop()
    tap("Карточки приложений");tap("Добавить")
    # Prefer unique test labels; if the picker is a paged catalogue, missing controls are reported honestly.
    tap("Найти приложение",timeout=5,required=False)
    if wait_visible("Найти приложение",3):typ("QA-Alpha")
    hide_keyboard();tap("QA-Alpha",last=True)
    tap("Добавить и выбрать серверы")
    tap_scroll("Напрямую");time.sleep(2)
    # Direct selection persists immediately; no keyboard or save dialog here.
    status("cards-direct-configured")
    tap("Включить")
    tap("OK",timeout=5,required=False) or tap("ОК",timeout=5,required=False)
    if not wait_visible("Выключить",35):
        status("cards-not-active");raise RuntimeError("App routes mode did not activate")
    time.sleep(3);status("cards-active")
    a=probe(PKGS[0],"cards0");b=probe(PKGS[1],"cards1")
    ok=all("alias=DIRECT" in r and "tcp=VIA_PROXY" not in r for r in (a,b))
    status("cards-after");verdict("CARDS_DIRECT","direct transport PASS; inspect actual service ownership" if ok else "FAIL")
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","keys","--ei","routeTab","0");time.sleep(2)
    tap("Карточки приложений",timeout=8,required=False)
    tap("Выключить",timeout=5,required=False)
    return ok
def cards_page():
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","keys","--ei","routeTab","0");time.sleep(3)
    tap("Карточки приложений")
def mixed_cards_case():
    cards_page()
    tap("Добавить",last=False)
    tap("Найти приложение");typ("QA-Beta");hide_keyboard();tap("QA-Beta",last=True)
    tap("Добавить и выбрать серверы")
    tap_scroll("Через сервер")
    if not wait_visible("Применить",5):tap_scroll("Выбрать серверы")
    if not tap("QA-OWNED",contains=True,timeout=8,required=False):
        tap_scroll("Добавить свой адрес")
        tap_scroll("203.0.113.5:1080, vless://… или https://подписка")
        typ("socks5://10.0.2.2:19080#QA-CARD");hide_keyboard()
        tap_scroll("Добавить и отметить")
    tap_scroll("Применить");time.sleep(2)
    status("mixed-configured")
    tap("Включить")
    tap("OK",timeout=5,required=False) or tap("ОК",timeout=5,required=False)
    if not wait_visible("Выключить",35):
        status("mixed-not-active");raise RuntimeError("Mixed cards not active")
    status("mixed-active")
    a=probe(PKGS[0],"mixed0");b=probe(PKGS[1],"mixed1")
    status("mixed-after")
    ok="alias=DIRECT" in a and "tcp=VIA_PROXY" not in a and "tls=VIA_PROXY" not in a and "tcp=VIA_PROXY" in b and "tls=VIA_PROXY" in b
    verdict("CARDS_MIXED","PASS" if ok else "FAIL")
    cards_page();tap("Выключить")
    return ok
def transition_case(listener):
    # The exact standalone DPI listener is requested or stopped through actual UI, never inferred from a setting.
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","dpi");time.sleep(2)
    if tap("Остановить",timeout=3,required=False):time.sleep(2)
    if listener:
        tap_scroll("Прокси без VPN");tap_scroll("Запустить")
        if not wait_visible("Остановить",25):raise RuntimeError("DPI listener did not start")
        row=probe(PKGS[0],"dpi-transition-listener")
        if "localSocks=LOCAL_SOCKS_OK" not in row:raise RuntimeError("DPI listener not proven")
    cards_page();tap("Включить")
    tap("OK",timeout=5,required=False) or tap("ОК",timeout=5,required=False)
    if not wait_visible("Выключить",35):raise RuntimeError("Cards not active before transition")
    status("switch-cards-"+str(listener))
    # Switch through the user-facing control; do not presume simultaneous Android VPN can coexist.
    dashboard();tap("QA-OWNED",contains=True)
    choose_scope("Все");start("switch-"+str(listener),"Через сервер")
    rows=[probe(pkg,"switch"+str(listener)+str(i)) for i,pkg in enumerate(PKGS)]
    status("switch-general-"+str(listener))
    ok=all("tcp=VIA_PROXY" in row and "tls=VIA_PROXY" in row for row in rows)
    stop()
    adb("shell","am","start","-n","ms.contour.scope/.ui.ShellActivity","--es","route","dpi");time.sleep(2)
    if tap("Остановить",timeout=3,required=False):time.sleep(2)
    verdict("TRANSITION_DPI_"+str(listener),"PASS" if ok else "FAIL")
    return ok
def main():
    global TLS_CTX
    outcomes={}
    with Server(("127.0.0.1",SOCKS),Fixture) as socks,Server(("127.0.0.1",HTTP),Direct) as direct,Server(("127.0.0.1",TLS),DirectTls) as tls_server,tempfile.TemporaryDirectory() as d:
        tmp=pathlib.Path(d)
        key=tmp/"probe-key.pem"; crt=tmp/"probe-cert.pem"
        run("openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-subj","/CN=qa.contour.test","-keyout",str(key),"-out",str(crt))
        TLS_CTX=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);TLS_CTX.load_cert_chain(str(crt),str(key))
        pin=hashlib.sha256(ssl.PEM_cert_to_DER_cert(crt.read_text())).hexdigest()
        for srv in (socks,direct,tls_server):threading.Thread(target=srv.serve_forever,daemon=True).start()
        for p,l in zip(PKGS,["QA-Alpha","QA-Beta"]):build_probe(p,l,tmp,pin)
        for i,pkg in enumerate(PKGS):
            base=probe(pkg,"baseline"+str(i))
            assert "alias=DIRECT" in base and "tlsAlias=DIRECT" in base and "tcp=VIA_PROXY" not in base and "tls=VIA_PROXY" not in base,"baseline not isolated for "+pkg
        try:
            routing();import_profile("socks5://10.0.2.2:19080#QA-OWNED","QA-OWNED")
            verdict("IMPORT","PASS")
        except Exception as e:
            verdict("IMPORT","NOT_PROVED: "+type(e).__name__+" "+str(e)[:180])
            status("import-failure")
            adb("shell","am","force-stop","ms.contour.scope");time.sleep(2);dashboard()
        cases=[("SERVER_ONLY",lambda:server_case("only","Только эти",{0},("QA-Alpha",))),
               ("SERVER_EXCEPT",lambda:server_case("except","Кроме этих",{0},("QA-Alpha","QA-Beta"))),
               ("SERVER_ALL",lambda:server_case("all","Все",{0,1})),
               ("HOSTS",hosts_case),("LOCAL",local_case),("SINGBOX",lambda:singbox_case(tmp)),
               ("DPI_PROXY",dpi_proxy_case),("DPI_VPN_ONLY",lambda:dpi_vpn_case("dpionly","VPN: только выбранные",[0],("QA-Alpha",))),
               ("DPI_VPN_EXCEPT",lambda:dpi_vpn_case("dpiexcept","VPN: все, кроме выбранных",[0],("QA-Alpha","QA-Beta"))),
               ("DPI_VPN_ALL",lambda:dpi_vpn_case("dpiall","VPN: все приложения",[0,1])),("CARDS_DIRECT",cards_case)]
        for name,f in cases:
            try:outcomes[name]=bool(f())
            except Exception as e:
                outcomes[name]=False;verdict(name,"NOT_PROVED: "+type(e).__name__+" "+str(e)[:180])
                status(name+"-failure")
                try:adb("shell","am","force-stop","ms.contour.scope");time.sleep(2);dashboard()
                except Exception as reset:log("reset: "+type(reset).__name__)
        if outcomes.get("CARDS_DIRECT"):
            for name,f in [("CARDS_MIXED",mixed_cards_case),("TRANSITION_DPI_OFF",lambda:transition_case(False)),("TRANSITION_DPI_ON",lambda:transition_case(True))]:
                try:outcomes[name]=bool(f())
                except Exception as e:
                    outcomes[name]=False;verdict(name,"NOT_PROVED: "+type(e).__name__+" "+str(e)[:180])
                    status(name+"-failure")
                    try:adb("shell","am","force-stop","ms.contour.scope");time.sleep(2);dashboard()
                    except Exception:pass
        else:
            for name in ("CARDS_MIXED","TRANSITION_DPI_OFF","TRANSITION_DPI_ON"):
                outcomes[name]=False;verdict(name,"BLOCKED: direct card prerequisite not active")
        for name,ok in outcomes.items():log("SUMMARY "+name+" "+("PASS" if ok else "NOT_PROVED"))
        if not all(outcomes.values()):raise AssertionError("Mode matrix contains unverified behavior")
if __name__=="__main__":main()
