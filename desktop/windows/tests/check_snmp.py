"""Synthetic read-only UDP SNMP fixture, no real device."""
import socketserver,subprocess,sys,threading
def take(data,tag):
    assert len(data)>=2 and data[0]==tag;n=data[1];pos=2
    if n&128:
        k=n&127;n=int.from_bytes(data[pos:pos+k],"big");pos+=k
    assert pos+n<=len(data);return data[pos:pos+n],data[pos+n:]
def tlv(tag,data):assert len(data)<128;return bytes([tag,len(data)])+data
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        data,s=self.request;msg,rest=take(data,48);assert not rest
        version,msg=take(msg,2);assert version==b"\1";community,msg=take(msg,4);assert community==b"owned-read"
        tag=msg[0];assert tag in (160,161);pdu,rest=take(msg,tag);assert not rest
        ident,pdu=take(pdu,2);error,pdu=take(pdu,2);index,pdu=take(pdu,2);assert error==index==b"\0"
        bindings,rest=take(pdu,48);assert not rest
        binding,rest=take(bindings,48);assert not rest;oid,binding=take(binding,6);null,rest=take(binding,5);assert not null and not rest
        root=bytes([43,6,1,2,1,1]);first=root+b"\1\0";second=root+b"\2\0";outside=bytes([43,6,1,2,1,2])
        if tag==160:assert oid==first;answer_oid=first;value=tlv(4,b"owned")
        elif oid==root:answer_oid=first;value=tlv(4,b"owned")
        elif oid==first:answer_oid=second;value=tlv(2,b"*")
        else:assert oid==second;answer_oid=outside;value=tlv(2,b"\0")
        self.server.seen.append((tag,oid))
        pdu=tlv(2,ident)+tlv(2,b"\0")+tlv(2,b"\0")+tlv(48,tlv(48,tlv(6,answer_oid)+value))
        s.sendto(tlv(48,tlv(2,b"\1")+tlv(4,community)+tlv(162,pdu)),self.client_address)
with socketserver.UDPServer(("127.0.0.1",0),Handler) as server:
    server.seen=[];thread=threading.Thread(target=server.serve_forever);thread.start()
    try:subprocess.run([sys.argv[1],str(server.server_address[1])],check=True,timeout=25);assert [x[0] for x in server.seen]==[160,161,161,161],server.seen
    finally:server.shutdown();thread.join()
