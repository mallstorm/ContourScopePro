# Owned UDP loopback fixture; no multicast or external service.
import tempfile, pathlib, time, socket, struct, subprocess, threading, sys
def name(labels):
    return b"".join(bytes([len(t)])+t for t in labels.split(b"."))+b"\x00"
def rr(owner,typ,data):
    return owner+struct.pack("!HHIH",typ,0x8001,120,len(data))+data
def reply(q,kind):
    if kind==b"_services._dns-sd._udp.local":
        body=b"".join(rr(b"\xc0\x0c",12,name(k)) for k in (b"_contour._tcp.local",b"_contour._udp.local",b"_snmp._tcp.local"))
        return q[:2]+struct.pack("!HHHHH",0x8400,1,3,0,0)+q[12:]+body
    if kind==b"_mqtt._tcp.local":
        answers,additional=b"",b""
        for label,port in ((b"Plain",1887),(b"Collision",8887)):
            instance=name(label+b"."+kind);target=name(b"server.local")
            answers+=rr(b"\xc0\x0c",12,instance)
            additional+=rr(instance,33,struct.pack("!HHH",0,0,port)+target)
        additional+=rr(name(b"server.local"),1,socket.inet_aton("127.0.0.1"))
        return q[:2]+struct.pack("!HHHHH",0x8400,1,2,0,3)+q[12:]+answers+additional
    port=8080 if kind==b"_http._tcp.local" else 3399 if kind==b"_rdp._tcp.local" else 2222 if kind==b"_ssh._tcp.local" else 5907 if kind==b"_rfb._tcp.local" else 5911 if kind==b"_vnc._tcp.local" else 8559 if kind==b"_rtsp._tcp.local" else 2327 if kind==b"_telnet._tcp.local" else 8887 if kind==b"_mqtts._tcp.local" else 9447 if kind==b"_secure-mqtt._tcp.local" else 1161 if kind in (b"_snmp._udp.local",b"_snmp._tcp.local") else 12345
    instance=name(b"Fixture."+kind);target=name(b"server.local")
    body=rr(b"\xc0\x0c",12,instance)+rr(instance,33,struct.pack("!HHH",0,0,port)+target)+rr(target,1,socket.inet_aton("127.0.0.1"))+rr(target,1,socket.inet_aton("8.8.8.8"))
    return q[:2]+struct.pack("!HHHHH",0x8400,1,1,0,3)+q[12:]+body
def question(q):
    off=12;labels=[]
    while q[off]:
        n=q[off];off+=1;labels.append(q[off:off+n]);off+=n
    assert q[off+1:]==b"\x00\x0c\x00\x01"
    return b".".join(labels)
errors=[];seen=set();counts={};stop=threading.Event()
with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as srv,socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as wrong:
    receipt=pathlib.Path(tmp)/"first-revoked-job-datagram";srv.bind(("127.0.0.1",0));wrong.bind(("127.0.0.1",0));srv.settimeout(.2)
    def worker():
        try:
            while not stop.is_set():
                try:q,addr=srv.recvfrom(65536)
                except socket.timeout:continue
                assert addr[0]=="127.0.0.1"
                kind=question(q);seen.add(kind);counts[kind]=counts.get(kind,0)+1
                if kind==b"_services._dns-sd._udp.local" and counts[kind]==2:receipt.write_text("received")
                if kind in (b"_services._dns-sd._udp.local",b"_http._tcp.local",b"_rdp._tcp.local",b"_ssh._tcp.local",b"_rfb._tcp.local",b"_vnc._tcp.local",b"_rtsp._tcp.local",b"_telnet._tcp.local",b"_mqtt._tcp.local",b"_mqtts._tcp.local",b"_secure-mqtt._tcp.local",b"_snmp._udp.local",b"_snmp._tcp.local",b"_contour._tcp.local",b"_contour._udp.local"):
                    packet=reply(q,kind)
                    if kind==b"_http._tcp.local":
                        bad=bytes([packet[0]^0xff])+packet[1:]
                        srv.sendto(bad,addr);wrong.sendto(packet,addr)
                    srv.sendto(packet,addr)
        except Exception as e:errors.append(str(e))
    th=threading.Thread(target=worker,daemon=True);th.start()
    try:proc=subprocess.run([sys.argv[1],str(srv.getsockname()[1]),str(receipt)],timeout=30);time.sleep(.25)
    finally:stop.set();th.join(2)
    assert not errors,errors
    assert b"_http._tcp.local" in seen and b"_contour._tcp.local" in seen,seen
    assert proc.returncode==0
    assert counts.get(b"_services._dns-sd._udp.local")==2 and counts.get(b"_http._tcp.local")==1 and counts.get(b"_rdp._tcp.local")==1 and counts.get(b"_ssh._tcp.local")==1 and counts.get(b"_rfb._tcp.local")==1 and counts.get(b"_vnc._tcp.local")==1 and counts.get(b"_rtsp._tcp.local")==1 and all(counts.get(k)==1 for k in (b"_snmp._udp.local",b"_snmp._tcp.local",b"_contour._udp.local",b"_contour._tcp.local")) and counts.get(b"_telnet._tcp.local")==1 and all(counts.get(k)==1 for k in (b"_mqtt._tcp.local",b"_mqtts._tcp.local",b"_secure-mqtt._tcp.local")) and sum(counts.values())==23,counts
