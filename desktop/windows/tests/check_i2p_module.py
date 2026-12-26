"""Offline I2P module startup only (not network/bootstrap success)."""
import pathlib,sys,socket,subprocess,tempfile,time,zipfile
module=pathlib.Path(sys.argv[1]).resolve()
exe=module/"i2pd.exe"
with socket.socket() as s:s.bind(("127.0.0.1",0));port=s.getsockname()[1]
with tempfile.TemporaryDirectory(prefix="contour-i2pd-fixture-") as d:
    root=pathlib.Path(d)
    # No peers or remote reseed; one unpublished NTCP2 transport required by daemon startup.
    # Binding is loopback-only; no public ingress or Windows registration.
    conf=root/"i2pd.conf";conf.write_text("",encoding="ascii")
    tunnels=root/"tunnels.conf";tunnels.write_text("",encoding="ascii")
    reseed=root/"empty.zip"
    with zipfile.ZipFile(reseed,"w"):pass
    args=[str(exe),"--datadir="+d,"--conf="+str(conf),"--tunconf="+str(tunnels),"--certsdir="+str(module/"certificates"),"--notransit","--ntcp2.enabled=true","--ntcp2.published=false","--address4=127.0.0.1","--nettime.enabled=false","--ssu2.enabled=false","--reseed.threshold=0","--reseed.zipfile="+str(reseed),"--addressbook.enabled=false","--upnp.enabled=false","--http.enabled=false","--httpproxy.enabled=false","--socksproxy.enabled=true","--socksproxy.address=127.0.0.1","--socksproxy.port="+str(port),"--socksproxy.outproxy.enabled=false","--sam.enabled=false","--bob.enabled=false","--i2cp.enabled=false","--i2pcontrol.enabled=false","--log=file","--logfile="+str(root/"i2pd.log")]
    p=subprocess.Popen(args,cwd=d)
    try:
        for _ in range(60):
            if p.poll() is not None:raise RuntimeError(f"i2pd exited ({p.returncode})")
            try:
                with socket.create_connection(("127.0.0.1",port),.3) as client:
                    client.settimeout(2);client.sendall(b"\x05\x01\x00")
                    data=client.recv(2)
                    if data==b"\x05\x00":break
            except OSError:time.sleep(.15)
        else:raise RuntimeError("i2pd SOCKS5 not listening")
        owner=subprocess.check_output(["powershell.exe","-NoLogo","-NoProfile","-NonInteractive","-Command",f"@(Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort {port} -State Listen -ErrorAction SilentlyContinue).OwningProcess"],text=True,timeout=10)
        assert [int(x) for x in owner.split()]==[p.pid],owner
        print("PASS owned offline i2pd SOCKS5 listener; no I2P bootstrap claim")
    except:
        log=root/"i2pd.log"
        if log.exists():print(log.read_text(errors="replace")[-3000:])
        raise
    finally:
        if p.poll() is None:
            p.terminate()
            try:p.wait(timeout=5)
            except subprocess.TimeoutExpired:p.kill();p.wait(timeout=5)
    with socket.socket() as checker:
        checker.settimeout(.5)
        if checker.connect_ex(("127.0.0.1",port))==0:raise RuntimeError("i2pd listener remains after stop")
print("PASS i2pd listener removed after test stop")
