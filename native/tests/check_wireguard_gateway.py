import json,subprocess,socket,threading,time,os,struct,pathlib,sys
from contextlib import closing
BIN=sys.argv[1]
def key():
    fields=dict(line.split(': ',1) for line in subprocess.check_output([BIN,'generate','wg-keypair'],text=True).splitlines() if ': ' in line)
    return fields['PrivateKey'],fields['PublicKey']
def free(typ):
    with closing(socket.socket(socket.AF_INET,typ)) as s:
        s.bind(('127.0.0.1',0));return s.getsockname()[1]
a,ap=key();b,bp=key(); wport=free(socket.SOCK_DGRAM); sport=free(socket.SOCK_STREAM); tcp=free(socket.SOCK_STREAM); udp=free(socket.SOCK_DGRAM)
def echo_tcp():
    with socket.socket() as s:
        s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1);s.bind(('127.0.0.1',tcp));s.listen()
        c,_=s.accept()
        with c:
            got=c.recv(100);assert got==b'owned-tcp'
            c.sendall(b'owned-tcp-reply')
def echo_udp():
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
        s.bind(('127.0.0.1',udp))
        got,client=s.recvfrom(100)
        assert got==b'owned-udp';s.sendto(b'owned-udp-reply',client)
threading.Thread(target=echo_tcp,daemon=True).start()
threading.Thread(target=echo_udp,daemon=True).start()
server={'log':{'level':'debug'},'endpoints':[{'type':'wireguard','tag':'server','system':False,'address':['10.47.0.1/32'],'listen_port':wport,'private_key':a,'peers':[{'public_key':bp,'allowed_ips':['10.47.0.2/32']}]}], 'outbounds':[{'type':'direct','tag':'direct'}], 'route':{'final':'direct'}}
client={'log':{'level':'debug'},'inbounds':[{'type':'socks','tag':'test-in','listen':'127.0.0.1','listen_port':sport,'users':[{'username':'warp','password':'owned-test'}]}], 'endpoints':[{'type':'wireguard','tag':'test-out','system':False,'private_key':b,'address':['10.47.0.2/32'],'peers':[{'address':'127.0.0.1','port':wport,'public_key':ap,'allowed_ips':['0.0.0.0/0'],'persistent_keepalive_interval':25}]}], 'route':{'final':'test-out'}}
for n,c in [('server',server),('client',client)]:
    # WARP reserved bytes are supported configuration, but the owned remote peer is
    # a conventional WireGuard server, not Cloudflare's reserved-byte load balancer.
    c['endpoints'][0]['peers'][0]['reserved']=[1,2,3]
    pathlib.Path(n+'.json').write_text(json.dumps(c))
    subprocess.run([BIN,'check','-c',n+'.json'],check=True)
    del c['endpoints'][0]['peers'][0]['reserved']
    pathlib.Path(n+'.json').write_text(json.dumps(c))
processes=[]
def exact(s,n):
    b=b''
    while len(b)<n:
        d=s.recv(n-len(b))
        if not d: raise EOFError
        b+=d
    return b
def socks(cmd,port):
    s=socket.create_connection(('127.0.0.1',sport),timeout=10)
    s.sendall(b'\x05\x01\x02');assert exact(s,2)==b'\x05\x02'
    s.sendall(b'\x01\x04warp\x0aowned-test');assert exact(s,2)==b'\x01\x00'
    addr=socket.inet_aton('10.47.0.1') if cmd==1 else bytes(4)
    s.sendall(bytes([5,cmd,0,1])+addr+struct.pack('!H',port))
    resp=exact(s,4);assert resp[:2]==b'\x05\x00',resp
    if resp[3]==1: host=socket.inet_ntoa(exact(s,4))
    elif resp[3]==4: host=socket.inet_ntop(socket.AF_INET6,exact(s,16))
    else: host=exact(s,exact(s,1)[0]).decode()
    p=struct.unpack('!H',exact(s,2))[0]
    return s,host,p
try:
    for n in ('server','client'):
        log=open(n+'.log','w');processes.append((subprocess.Popen([BIN,'run','-c',n+'.json'],stdout=log,stderr=log),log))
        time.sleep(.6)
        if processes[-1][0].poll() is not None: raise RuntimeError(n+' core failed: '+pathlib.Path(n+'.log').read_text())
    s,_,_=socks(1,tcp)
    with s:
        s.sendall(b'owned-tcp');assert exact(s,15)==b'owned-tcp-reply'
    print('Owned WireGuard via SOCKS5 TCP: exact round trip PASS',flush=True)
    control,host,port=socks(3,0)
    with control, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as u:
        u.settimeout(10)
        target=b'\x00\x00\x00\x01'+socket.inet_aton('10.47.0.1')+struct.pack('!H',udp)
        u.sendto(target+b'owned-udp',(host if host != '0.0.0.0' else '127.0.0.1',port))
        got,_=u.recvfrom(100);assert got.endswith(b'owned-udp-reply'),got
    print('Owned WireGuard via SOCKS5 UDP ASSOCIATE: exact round trip PASS',flush=True)
except BaseException:
    for n in ('server','client'):
        log=pathlib.Path(n+'.log')
        if log.exists(): print(n+' log: '+log.read_text()[-6000:],flush=True)
    raise
finally:
    for p,l in processes:
        p.terminate()
        try:p.wait(timeout=2)
        except: p.kill()
        l.close()
    for n in ('server','client'):
        pathlib.Path(n+'.json').unlink(missing_ok=True)
