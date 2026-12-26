"""Offline I2P module startup only (not network/bootstrap success)."""
import pathlib,sys,socket,subprocess,tempfile,time,zipfile,ctypes,os,uuid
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
    headless=len(sys.argv)>2 and sys.argv[2]=="--headless-event"
    handle=None;kernel=ctypes.windll.kernel32
    env=os.environ.copy()
    if headless:
        name="Local\\ContourI2pStop-"+uuid.uuid4().hex
        kernel.CreateEventW.argtypes=[ctypes.c_void_p,ctypes.c_int,ctypes.c_int,ctypes.c_wchar_p]
        kernel.CreateEventW.restype=ctypes.c_void_p
        kernel.SetEvent.argtypes=[ctypes.c_void_p];kernel.CloseHandle.argtypes=[ctypes.c_void_p]
        handle=kernel.CreateEventW(None,1,0,name)
        if not handle:raise RuntimeError("Headless shutdown event creation failed")
        env["CONTOUR_I2P_STOP_EVENT"]=name
    p=subprocess.Popen(args,cwd=d,env=env,creationflags=subprocess.CREATE_NO_WINDOW if headless else 0)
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
        if headless:
            user32=ctypes.windll.user32
            windows=[]
            callback_type=ctypes.WINFUNCTYPE(ctypes.c_int,ctypes.c_void_p,ctypes.c_void_p)
            @callback_type
            def inspect(hwnd,lparam):
                pid=ctypes.c_ulong()
                user32.GetWindowThreadProcessId(ctypes.c_void_p(hwnd),ctypes.byref(pid))
                if pid.value==p.pid:windows.append(hwnd)
                return 1
            user32.EnumWindows(inspect,0)
            assert not windows,"Headless I2P created a top-level window"
            assert kernel.SetEvent(handle),"Graceful shutdown event failed"
            p.wait(timeout=15)
            assert p.returncode==0,p.returncode
            print("PASS no extra window and graceful shutdown through owned event")
    except:
        log=root/"i2pd.log"
        if log.exists():print(log.read_text(errors="replace")[-3000:])
        raise
    finally:
        if p.poll() is None:
            p.terminate()
            try:p.wait(timeout=5)
            except subprocess.TimeoutExpired:p.kill();p.wait(timeout=5)
        if handle:kernel.CloseHandle(handle)
    with socket.socket() as checker:
        checker.settimeout(.5)
        if checker.connect_ex(("127.0.0.1",port))==0:raise RuntimeError("i2pd listener remains after stop")
print("PASS i2pd listener removed after test stop")
