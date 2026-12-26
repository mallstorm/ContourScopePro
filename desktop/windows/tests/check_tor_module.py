"""Tor expert-bundle offline ControlPort fixture; no network bootstrapping or public traffic."""
import pathlib,sys,socket,subprocess,tempfile,time
exe=pathlib.Path(sys.argv[1]).resolve()
def port():
    with socket.socket() as s:
        s.bind(("127.0.0.1",0))
        return s.getsockname()[1]
def command(sock,file,cmd):
    sock.sendall(cmd.encode("ascii")+b"\r\n")
    lines=[]
    for _ in range(100):
        line=file.readline(4096)
        if not line:raise RuntimeError("Tor control reply ended")
        lines.append(line.decode("ascii","replace").rstrip())
        if len(line)>3 and line[3:4]==b" ":break
    else:raise RuntimeError("Tor control reply limit")
    if not lines[-1].startswith("250 "):raise RuntimeError("Tor control command rejected: "+str(lines))
    return lines
control=port()
with tempfile.TemporaryDirectory(prefix="contour-tor-fixture-") as d:
    root=pathlib.Path(d)
    cookie=root/"control_auth_cookie"
    log=root/"tor.log"
    conf=root/"torrc"
    conf.write_text("",encoding="ascii")
    args=[str(exe),"-f",str(conf),"--DataDirectory",str(root),"--DisableNetwork","1","--ClientOnly","1","--SocksPort","0","--ControlPort","127.0.0.1:"+str(control),"--CookieAuthentication","1","--CookieAuthFile",str(cookie),"--Log","notice stdout"]
    p=None
    try:
        with log.open("wb") as output:
            p=subprocess.Popen(args,cwd=str(exe.parent),stdout=output,stderr=output)
        for _ in range(80):
            if p.poll() is not None:raise RuntimeError("Tor exited during offline startup")
            if cookie.is_file() and cookie.stat().st_size==32:
                try:client=socket.create_connection(("127.0.0.1",control),.2);break
                except OSError:pass
            time.sleep(.1)
        else:raise RuntimeError("Tor control port not ready")
        with client:
            client.settimeout(3)
            owner=subprocess.check_output(["powershell.exe","-NoLogo","-NoProfile","-NonInteractive","-Command",f"@(Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort {control} -State Listen -ErrorAction SilentlyContinue).OwningProcess"],text=True,timeout=10)
            assert [int(x) for x in owner.split()]==[p.pid],owner
            with client.makefile("rb") as f:
                command(client,f,"AUTHENTICATE "+cookie.read_bytes().hex())
                assert any("DisableNetwork=1" in line for line in command(client,f,"GETCONF DisableNetwork"))
                phase=command(client,f,"GETINFO status/bootstrap-phase")
                assert any("PROGRESS=0" in line for line in phase),phase
                command(client,f,"SIGNAL SHUTDOWN")
        p.wait(timeout=15)
        assert p.returncode==0,p.returncode
        print("PASS verified Tor native process, cookie-authenticated owned ControlPort, disabled network, clean shutdown")
    except:
        if log.exists():print(log.read_text(errors="replace")[-3000:])
        raise
    finally:
        if p and p.poll() is None:
            p.terminate()
            try:p.wait(timeout=5)
            except subprocess.TimeoutExpired:p.kill();p.wait(timeout=5)
    with socket.socket() as s:
        s.settimeout(.3)
        assert s.connect_ex(("127.0.0.1",control))!=0,"Tor ControlPort remains after shutdown"
