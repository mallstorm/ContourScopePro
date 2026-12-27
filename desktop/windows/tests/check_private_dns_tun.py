"""Disposable elevated Windows full TUN with owned fake private destinations."""
import ctypes,os,pathlib,queue,shutil,subprocess,sys,tempfile,threading,uuid
from private_dns_fixture import *
if os.name!="nt" or os.environ.get("GITHUB_ACTIONS")!="true" or not ctypes.windll.shell32.IsUserAnAdmin():
    print("Requires disposable elevated Windows CI");sys.exit(77)
core,client,supervisor=map(lambda x:pathlib.Path(x).resolve(),sys.argv[1:4])
with tempfile.TemporaryDirectory(prefix="contour-private-tun-") as temp,SocksFixture(NAMES[0]) as tor,SocksFixture(NAMES[1]) as i2p:
    root=pathlib.Path(temp);allowed=root/"browser.exe";denied=root/"blocked.exe";shutil.copy2(client,allowed);shutil.copy2(client,denied)
    guid=str(uuid.uuid4());log=root/"xray.log"
    proc=subprocess.Popen([str(supervisor),str(core),"ContourLabFull-"+guid[:8],guid,str(allowed),str(denied),str(tor.server_address[1]),"https://127.0.0.1:18480/dns-query",str(log),"--private",str(i2p.server_address[1])],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,bufsize=1)
    q=queue.Queue();lines=[]
    def read():
        try:
            for line in proc.stdout:line=line.strip();lines.append(line);q.put(line)
        finally:q.put(None)
    reader=threading.Thread(target=read,name="full-private-supervisor-output");reader.start()
    ready=False
    try:
        while True:
            line=q.get(timeout=55)
            if line is None:raise RuntimeError("Supervisor exited: "+str(lines))
            if line=="READY":ready=True;break
        address=None
        for name,fixture in zip(NAMES,(tor,i2p)):
            for qtype in (1,28):
                ip=dns_query("198.18.0.2",53,name,qtype)
                result=subprocess.run([str(allowed),ip,str(PORT)],capture_output=True,text=True,timeout=12)
                assert result.returncode==0,(name,ip,result.stdout,result.stderr)
                if qtype==1:address=ip
            assert fixture.count==2,"Remote name/route mismatch"
        assert tor.count==2 and i2p.count==2
        result=subprocess.run([str(denied),address,str(PORT)],capture_output=True,text=True,timeout=12)
        assert result.returncode!=0 and tor.count==2 and i2p.count==2,"Unselected process reached private gateway"
        result=subprocess.run([str(allowed),address,str(PORT),"udp"],capture_output=True,text=True,timeout=12)
        assert result.returncode!=0 and tor.count==2 and i2p.count==2,"UDP reached TCP-only private gateway"
    except Exception:
        if log.exists():print(log.read_text(errors="replace")[-4500:])
        raise
    finally:
        if proc.poll() is None:
            try:proc.stdin.write("STOP\n");proc.stdin.flush()
            except OSError:pass
            try:proc.wait(55)
            except subprocess.TimeoutExpired:proc.kill();proc.wait()
        reader.join(timeout=10)
        if reader.is_alive():raise RuntimeError("Supervisor reader did not stop")
        try:proc.stdin.close()
        except OSError:pass
        proc.stdout.close()
        print("\n".join(lines),flush=True)
    assert ready and proc.returncode==0 and "STOPPED" in lines,"Rollback not confirmed"
    print("PASS full Wintun private A/AAAA, selected EXE SOCKS remote names, deny other EXE and UDP, restored baseline")
