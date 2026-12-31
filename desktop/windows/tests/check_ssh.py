"""Independent owned SSH/SFTP fixture. No external sshd, commands or accounts."""
import asyncio,asyncssh,os,pathlib,subprocess,sys,tempfile,threading,logging,re
test=pathlib.Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="contour-owned-ssh-") as tmp:
    base=pathlib.Path(tmp);remote=base/"remote";local=base/"local";remote.mkdir();local.mkdir()
    (remote/"a b.txt").write_bytes(b"fixture-bytes");(remote/"folder").mkdir()
    host_key=asyncssh.generate_private_key("ssh-rsa",key_size=2048)
    client_key=asyncssh.generate_private_key("ssh-rsa",key_size=2048)
    (local/"fixture-rsa.pem").write_bytes(client_key.export_private_key("pkcs1-pem"))
    fingerprint=host_key.get_fingerprint("sha256")
    attempts={"password":0,"key":0,"exec":0};connections=set();opened=[];auth_sources=[];ready=threading.Event();info={}
    rekey_context=None;rekey_completed=0
    class RekeyReceipts(logging.Handler):
        def emit(self,record):
            global rekey_context,rekey_completed
            # Only exact connection marker and completed exchange count; do not retain other logs or payload.
            msg=record.getMessage();marker=re.fullmatch(r"\[(conn=\d+)\] Owned rekey fixture connection",msg)
            if marker:rekey_context=marker.group(1)
            elif rekey_context is not None and msg==f"[{rekey_context}] Completed key exchange":rekey_completed+=1
    log=logging.getLogger("asyncssh");receipt_handler=RekeyReceipts();log.addHandler(receipt_handler);log.setLevel(logging.DEBUG);log.propagate=False;asyncssh.set_debug_level(1)
    class Server(asyncssh.SSHServer):
        def connection_made(self,conn):
            self.conn=conn;connections.add(conn);peer=conn.get_extra_info("peername");assert peer[0]=="127.0.0.1";self.source_port=peer[1];opened.append(self.source_port)
        def connection_lost(self,exc):
            connections.discard(self.conn);(local/f"closed-{self.source_port}").write_text("exact owned peer closed")
        def begin_auth(self,username):
            auth_sources.append(self.source_port);return True
        def password_auth_supported(self):return True
        def public_key_auth_supported(self):return True
        def validate_password(self,username,password):
            attempts["password"]+=1
            return username=="fixture-user" and password=="owned-password"
        def validate_public_key(self,username,key):
            attempts["key"]+=1
            return username=="fixture-user" and key.get_fingerprint("sha256")==client_key.get_fingerprint("sha256")
    class RekeyServer(Server):
        def connection_made(self,conn):
            super().connection_made(conn);conn.logger.debug1("Owned rekey fixture connection")
    async def rekey_process(p):
        attempts["exec"]+=1
        assert p.command=="fixture-rekey-command"
        for _ in range(32):
            p.stdout.write("0123456789ABCDEF"*64);await asyncio.sleep(.005)
        p.exit(0)
    async def process(p):
        attempts["exec"]+=1
        if p.command=="fixture-held-command":
            (local/"held-command-started").write_text("owned command started");await asyncio.sleep(60);return
        if p.command!="fixture-command":
            p.stderr.write("unexpected fixture command\n");p.exit(99);return
        p.stdout.write("owned-output\n");p.stderr.write("owned-stderr\n");p.exit(7)
    async def run():
        info["loop"]=asyncio.get_running_loop();info["done"]=asyncio.Event()
        listener=await asyncssh.create_server(Server,"127.0.0.1",0,server_host_keys=[host_key],
            kex_algs=["diffie-hellman-group14-sha256"],encryption_algs=["aes128-ctr"],
            mac_algs=["hmac-sha2-256"],process_factory=process,
            sftp_factory=lambda chan:asyncssh.SFTPServer(chan,chroot=str(remote)),sftp_version=3)
        rekey_listener=None
        try:
            rekey_listener=await asyncssh.create_server(RekeyServer,"127.0.0.1",0,server_host_keys=[host_key],
                kex_algs=["diffie-hellman-group14-sha256"],encryption_algs=["aes128-ctr"],mac_algs=["hmac-sha2-256"],
                rekey_bytes=4096,process_factory=rekey_process,sftp_factory=lambda chan:asyncssh.SFTPServer(chan,chroot=str(remote)),sftp_version=3)
            info["port"]=listener.get_port();info["rekey_port"]=rekey_listener.get_port();ready.set();await info["done"].wait()
        finally:
            listener.close();await listener.wait_closed()
            if rekey_listener is not None:rekey_listener.close();await rekey_listener.wait_closed()
            active=list(connections)
            for conn in active:conn.close()
            if active:await asyncio.gather(*(conn.wait_closed() for conn in active),return_exceptions=True)
    def thread_main():
        try:asyncio.run(run())
        except BaseException as e:info["error"]=e;ready.set()
    thread=threading.Thread(target=thread_main,name="owned-ssh");thread.start()
    try:
        assert ready.wait(15),"SSH fixture not started"
        if "error" in info:raise info["error"]
        subprocess.run([str(test),str(info["port"]),str(local),fingerprint],check=True,timeout=105)
        assert attempts["password"]==1,attempts
        assert attempts["key"]>=1 and attempts["exec"]==2,attempts
        assert (remote/"a b.txt").read_bytes()==b"fixture-bytes"
        assert sorted(p.name for p in remote.iterdir())==["a b.txt","folder"]
        assert (local/"download.txt").read_bytes()==b"fixture-bytes"
        print("PASS independent SSH/SFTP fixture: wrong host rejected before auth, file effects and command invocations verified",flush=True)
        baseline=len(opened);auth_before=len(auth_sources);key_before=attempts["key"]
        subprocess.run([str(test),"scoped",str(info["port"]),str(local),fingerprint],check=True,timeout=35)
        assert len(opened)==baseline+5 and len(set(opened))==len(opened),(baseline,len(opened),len(set(opened)))
        assert auth_sources[auth_before:]==opened[baseline+3:],(auth_sources[auth_before:],opened[baseline:])
        assert attempts["password"]==3 and attempts["key"]==key_before and attempts["exec"]==4,attempts
        assert (local/"held-command-started").is_file()
        assert (remote/"a b.txt").read_bytes()==b"fixture-bytes" and sorted(p.name for p in remote.iterdir())==["a b.txt","folder"]
        print("PASS independent scoped SSH/SFTP fixture: five exact loopback connections, only two auth and two exec requests, preauth/idle/in-flight revoke observed by exact server peer; no subsequent command/auth",flush=True)
        rekey_before=len(opened);rekey_auth_before=len(auth_sources)
        subprocess.run([str(test),"rekey",str(info["rekey_port"]),str(local),fingerprint],check=True,timeout=20)
        assert len(opened)==rekey_before+1 and auth_sources[rekey_auth_before:]==opened[rekey_before:]
        assert attempts["password"]==4 and attempts["key"]==key_before and attempts["exec"]==5,attempts
        assert rekey_context is not None and rekey_completed>=2,(rekey_context is not None,rekey_completed)
        assert (remote/"a b.txt").read_bytes()==b"fixture-bytes" and sorted(p.name for p in remote.iterdir())==["a b.txt","folder"]
        print(f"PASS independent owned same-key SSH rekey: one exact peer/auth/exec, completed exchanges={rekey_completed}, no additional credential/command; no physical rotation claim",flush=True)
    finally:
        if "done" in info:info["loop"].call_soon_threadsafe(info["done"].set)
        thread.join(timeout=15)
        if thread.is_alive():raise RuntimeError("SSH fixture did not stop")
        if "error" in info:raise info["error"]
