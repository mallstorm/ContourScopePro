# Owned UDP loopback only. Native XmlLite parses the independent SOAP responses.
import tempfile, pathlib, time, socket, subprocess, threading, sys, xml.etree.ElementTree as ET
SOAP="http://www.w3.org/2003/05/soap-envelope"
ADDRS=["http://schemas.xmlsoap.org/ws/2004/08/addressing","http://www.w3.org/2005/08/addressing"]
DISCS=["http://schemas.xmlsoap.org/ws/2005/04/discovery","http://docs.oasis-open.org/ws-dd/ns/discovery/2009/01"]
def response(i,mid):
    a,d=ADDRS[i],DISCS[i]
    endpoint="urn:uuid:11111111-2222-3333-4444-%012d"%(i+1)
    return (f'<s:Envelope xmlns:s="{SOAP}" xmlns:a="{a}" xmlns:d="{d}" xmlns:dn="http://www.onvif.org/ver10/network/wsdl"><s:Header><a:Action>{d}/ProbeMatches</a:Action><a:RelatesTo>{mid}</a:RelatesTo></s:Header><s:Body><d:ProbeMatches><d:ProbeMatch><a:EndpointReference><a:Address>{endpoint}</a:Address></a:EndpointReference><d:Types>dn:NetworkVideoTransmitter</d:Types><d:XAddrs>http://127.0.0.1:8080/onvif/device_service http://192.168.100.1/private http://8.8.8.8/never</d:XAddrs></d:ProbeMatch></d:ProbeMatches></s:Body></s:Envelope>').encode()
errors=[];seen=set();counts={};stop=threading.Event()
with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as srv:
    receipt=pathlib.Path(tmp)/"first-revoked-job-datagram";srv.bind(("127.0.0.1",0));srv.settimeout(.2)
    def worker():
        try:
            while not stop.is_set():
                try:q,source=srv.recvfrom(32768)
                except socket.timeout:continue
                root=ET.fromstring(q);header=root.find(f"{{{SOAP}}}Header")
                i=next(i for i,a in enumerate(ADDRS) if header.find(f"{{{a}}}MessageID") is not None)
                a,d=ADDRS[i],DISCS[i];mid=header.findtext(f"{{{a}}}MessageID")
                assert header.findtext(f"{{{a}}}Action")==d+"/Probe"
                assert root.find(f"{{{SOAP}}}Body").find(f"{{{d}}}Probe") is not None
                assert source[0]=="127.0.0.1" and mid.startswith("urn:uuid:")
                seen.add(i);counts[i]=counts.get(i,0)+1
                if i==0 and counts[i]==2:receipt.write_text("received")
                valid=response(i,mid)
                srv.sendto(response(i,"urn:uuid:00000000-0000-0000-0000-000000000000"),source)
                srv.sendto(b'<!DOCTYPE s:Envelope [<!ENTITY x SYSTEM "file:///never">]>'+valid,source)
                srv.sendto(valid,source);srv.sendto(valid,source)
        except Exception as e:errors.append(str(e))
    th=threading.Thread(target=worker,daemon=True);th.start()
    try:proc=subprocess.run([sys.argv[1],str(srv.getsockname()[1]),str(receipt)],timeout=30);time.sleep(.25)
    finally:stop.set();th.join(2)
    assert not errors,errors
    assert seen=={0,1},seen
    assert proc.returncode==0
    assert counts=={0:2,1:1},counts
