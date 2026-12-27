"""Actual Xray FakeDNS + SOCKS remote names on owned loopback, no OS routes."""
import json,pathlib,subprocess,tempfile,time,sys,socket
from private_dns_fixture import *
core,generator=map(lambda x:pathlib.Path(x).resolve(),sys.argv[1:3])
with tempfile.TemporaryDirectory(prefix="contour-private-") as temp,SocksFixture(NAMES[0]) as tor,SocksFixture(NAMES[1]) as i2p:
    root=pathlib.Path(temp);path=root/"config.json";subprocess.run([str(generator),"--emit-private-local",str(path)],check=True,timeout=20)
    config=json.loads(path.read_text());sockport=free_port();dnsport=free_port(socket.SOCK_DGRAM)
    config["inbounds"]=[{"tag":"tun","protocol":"socks","listen":"127.0.0.1","port":sockport,"settings":{"auth":"noauth","udp":False},"sniffing":config["inbounds"][0]["sniffing"]},{"tag":"tun-dns","protocol":"dokodemo-door","listen":"127.0.0.1","port":dnsport,"settings":{"address":"127.0.0.1","port":53,"network":"udp"}}]
    config["routing"]["rules"][1]["inboundTag"].append("tun-dns")
    for out in config["outbounds"]:
        if out.get("tag")=="app-1":out["settings"]["port"]=tor.server_address[1]
        if out.get("tag")=="app-2":out["settings"]["port"]=i2p.server_address[1]
    config["dns"]["servers"][-1]="https://127.0.0.1:9/dns-query"
    config["log"]["loglevel"]="warning";path.write_text(json.dumps(config))
    subprocess.run([str(core),"run","-test","-config",str(path)],check=True,timeout=20)
    with (root/"log.txt").open("wb") as log:
        proc=subprocess.Popen([str(core),"run","-config",str(path)],stdout=log,stderr=log,cwd=core.parent)
        try:
            for _ in range(100):
                if proc.poll() is not None:raise RuntimeError("Xray exited")
                try:
                    with socket.create_connection(("127.0.0.1",sockport),.2):break
                except OSError:time.sleep(.05)
            else:raise RuntimeError("No local listener")
            for name,fixture in zip(NAMES,(tor,i2p)):
                for qtype in (1,28):
                    ip=dns_query("127.0.0.1",dnsport,name,qtype);connect_fixture(sockport,ip)
                assert fixture.count==2,f"Wrong remote names at {name}"
            print("PASS real FakeDNS A/AAAA -> selected SOCKS remote names (no ordinary DNS)")
        finally:
            proc.terminate()
            try:proc.wait(5)
            except subprocess.TimeoutExpired:proc.kill();proc.wait()
            if sys.exc_info()[0] is not None:print((root/"log.txt").read_text(errors="replace")[-3000:])
