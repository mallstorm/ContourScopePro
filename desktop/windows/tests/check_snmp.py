"""Independent owned read-only UDP SNMP fixture, no real device."""
import socket,socketserver,subprocess,sys,threading,tempfile,pathlib,time
def take(data,tag):
    assert len(data)>=2 and data[0]==tag;n=data[1];pos=2
    if n&128:
        k=n&127;assert k in (1,2);n=int.from_bytes(data[pos:pos+k],"big");pos+=k
    assert pos+n<=len(data);return data[pos:pos+n],data[pos+n:]
def tlv(tag,data):
    n=len(data)
    length=bytes([n]) if n<128 else bytes([0x81,n]) if n<=255 else b"\x82"+n.to_bytes(2,"big")
    return bytes([tag])+length+data
root=bytes([43,6,1,2,1,1]);first=root+b"\1\0";second=root+b"\2\0";outside=bytes([43,6,1,2,1,2])
def response(ident,community,oid,value):
    pdu=tlv(2,ident)+tlv(2,b"\0")+tlv(2,b"\0")+tlv(48,tlv(48,tlv(6,oid)+value))
    return tlv(48,tlv(2,b"\1")+tlv(4,community)+tlv(162,pdu))
def wait_file(p):
    until=time.monotonic()+3
    while not p.exists() and time.monotonic()<until:time.sleep(.01)
    assert p.exists(),p.name
class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        try:self.run()
        except BaseException as e:self.server.errors.append(repr(e))
    def run(self):
        data,s=self.request;msg,rest=take(data,48);assert not rest
        version,msg=take(msg,2);assert version==b"\1";community,msg=take(msg,4)
        tag=msg[0];assert tag in (160,161);pdu,rest=take(msg,tag);assert not rest
        ident,pdu=take(pdu,2);error,pdu=take(pdu,2);index,pdu=take(pdu,2);assert error==index==b"\0"
        bindings,rest=take(pdu,48);assert not rest
        binding,rest=take(bindings,48);assert not rest;oid,binding=take(binding,6);null,rest=take(binding,5);assert not null and not rest
        key=community.decode("ascii");assert self.client_address[0]=="127.0.0.1" and self.client_address[1]
        rows=self.server.seen.setdefault(key,[]);rows.append((tag,oid,ident,self.client_address[1]));step=len(rows)
        if key=="owned-read":
            if tag==160:assert oid==first;answer_oid=first;value=tlv(4,b"owned")
            elif oid==root:answer_oid=first;value=tlv(4,b"owned")
            elif oid==first:answer_oid=second;value=tlv(2,b"*")
            else:assert oid==second;answer_oid=outside;value=tlv(2,b"\0")
        elif key=="scope-get":
            assert tag==160 and oid==first and step==1
            fake=response(ident,community,oid,tlv(4,b"foreign-port"))
            with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as wrong:
                wrong.bind(("127.0.0.1",0));assert wrong.getsockname()[1]!=self.server.server_address[1]
                assert wrong.sendto(fake,self.client_address)==len(fake)
            # Distinct owned source with same source port; first try the loopback
            # address, then an actual existing local address from native inventory.
            # Destination always localhost. Never change interfaces or contact LAN.
            with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as wrong:
                try:wrong.bind(("127.0.0.2",self.server.server_address[1]))
                except OSError:
                    path=self.server.directory/"local-source.txt";wait_file(path);local=path.read_text().strip();assert local and local!="127.0.0.1"
                    wrong.bind((local,self.server.server_address[1]))
                assert wrong.getsockname()[0]!="127.0.0.1" and wrong.getsockname()[1]==self.server.server_address[1]
                fake2=response(ident,community,oid,tlv(4,b"foreign-address"))
                assert wrong.sendto(fake2,self.client_address)==len(fake2)
            self.server.foreign=True
            time.sleep(.05);answer_oid=oid;value=tlv(4,b"owned-scoped")
        elif key in ("scope-walk","scope-inflight","scope-token-stop","scope-duplicate","scope-decreasing","scope-next-null"):
            assert tag==161 and oid==(root if step==1 else first if step==2 else second)
            if step==1:answer_oid=first;value=tlv(4,b"owned")
            elif key=="scope-duplicate":answer_oid=first;value=tlv(4,b"duplicate")
            elif key=="scope-decreasing":answer_oid=root;value=tlv(4,b"decreasing")
            elif key=="scope-next-null":assert step==2;answer_oid=second;value=tlv(5,b"")
            elif key in ("scope-inflight","scope-token-stop"):
                assert step==2
                gate="inflight" if key=="scope-inflight" else "token"
                (self.server.directory/(gate+"-received")).write_text("received")
                wait_file(self.server.directory/(gate+"-release"))
                answer_oid=second;value=tlv(2,b"*")
            elif step==2:answer_oid=second;value=tlv(2,b"*")
            else:assert step==3;answer_oid=outside;value=tlv(2,b"\0")
        elif key in ("scope-exception","scope-end"):
            assert step==1
            if key=="scope-exception":assert tag==160 and oid==first;answer_oid=oid;value=tlv(0x81,b"")
            else:assert tag==161 and oid==root;answer_oid=oid;value=tlv(0x82,b"")
        elif key=="scope-cap":
            assert tag==161 and 1<=step<=64
            assert oid==(root if step==1 else root+bytes([step-1,0]))
            answer_oid=root+bytes([step,0]);value=tlv(4,b"owned")
        else:
            assert step==1
            if key.startswith("scope-next-"):assert tag==161 and oid==root
            else:assert tag==160 and oid==first
            answer_oid=oid;value=tlv(4,b"owned")
            if key=="scope-id":ident=bytes([1]) if ident!=b"\1" else bytes([2])
            elif key=="scope-community":community=b"another"
            elif key=="scope-trunc":
                packet=response(ident,community,oid,value)[:-1];s.sendto(packet,self.client_address);return
            elif key=="scope-wrong-oid":answer_oid=second
            elif key=="scope-exception-oid":answer_oid=second;value=tlv(0x81,b"")
            elif key=="scope-unknown":value=tlv(0x47,b"opaque")
            elif key=="scope-large":value=tlv(4,b"x"*1025)
            elif key=="scope-get-end":value=tlv(0x82,b"")
            elif key=="scope-get-null":value=tlv(5,b"")
            elif key=="scope-next-nosuch":value=tlv(0x80,b"")
            elif key=="scope-next-end-oid":answer_oid=first;value=tlv(0x82,b"")
            else:raise AssertionError("unexpected wire request "+key)
        packet=response(ident,community,answer_oid,value);assert s.sendto(packet,self.client_address)==len(packet)
with tempfile.TemporaryDirectory() as temp,socketserver.UDPServer(("127.0.0.1",0),Handler) as server:
    server.directory=pathlib.Path(temp);server.seen={};server.errors=[];server.foreign=False
    thread=threading.Thread(target=server.serve_forever);thread.start()
    try:
        subprocess.run([sys.argv[1],str(server.server_address[1]),temp],check=True,timeout=30)
        time.sleep(.15);assert not server.errors,server.errors
        counts={"owned-read":4,"scope-get":1,"scope-walk":3,"scope-exception":1,"scope-end":1,
            **dict.fromkeys(("scope-id","scope-community","scope-trunc","scope-wrong-oid","scope-exception-oid","scope-unknown","scope-large","scope-get-end","scope-get-null","scope-next-nosuch","scope-next-end-oid"),1),
            "scope-duplicate":2,"scope-decreasing":2,"scope-next-null":2,"scope-cap":64,"scope-inflight":2,"scope-token-stop":2}
        assert {k:len(v) for k,v in server.seen.items()}==counts
        assert [x[0] for x in server.seen["owned-read"]]==[160,161,161,161] and server.foreign
        for key,rows in server.seen.items():
            if key=="owned-read":continue
            expected_port=int((server.directory/(key+".port")).read_text())
            assert all(x[3]==expected_port for x in rows) and len({x[2] for x in rows})==len(rows) and all(0<int.from_bytes(x[2],"big")<=0x7fffffff for x in rows)
        print("PASS independent UDP SNMP legacy four datagrams, exact scoped source ports/nonzero unique IDs, foreign same-port address/wrong-port injections, provider/preflight zero and no further inflight datagrams; "+str(sum(counts.values()))+" total read-only datagrams")
    finally:server.shutdown();thread.join()
