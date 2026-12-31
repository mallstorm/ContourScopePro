"""Mandatory independent loopback fixture; no actual LAN/device or credentials."""
import ctypes, hashlib, os, pathlib, shutil, socket, ssl, subprocess, sys, tempfile, threading, time

if os.name != "nt" or os.environ.get("GITHUB_ACTIONS") != "true" or not ctypes.windll.shell32.IsUserAnAdmin():
    raise RuntimeError("Requires disposable elevated Windows CI")
test = pathlib.Path(sys.argv[1]).resolve()
openssl = shutil.which("openssl")
if not openssl:
    candidate = pathlib.Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "Git" / "usr" / "bin" / "openssl.exe"
    if candidate.is_file():
        openssl = str(candidate)
if not openssl:
    raise RuntimeError("OpenSSL unavailable")

def read_exact(sock, n):
    out = b""
    while len(out) < n:
        chunk = sock.recv(n - len(out))
        if not chunk:
            raise EOFError("short echo input")
        out += chunk
    return out

def cert(root, tag, ip):
    pem, key, der = [root / (tag + suffix) for suffix in (".pem", ".key", ".cer")]
    subprocess.run([openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", str(key),
                    "-out", str(pem), "-days", "1", "-subj", "/CN=Contour owned Native Console " + tag,
                    "-addext", "subjectAltName=IP:" + ip, "-addext", "basicConstraints=critical,CA:TRUE",
                    "-addext", "extendedKeyUsage=serverAuth"], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run([openssl, "x509", "-in", str(pem), "-outform", "DER", "-out", str(der)], check=True)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(pem, key)
    return context, der, hashlib.sha1(der.read_bytes()).hexdigest()

def run(root, scenario, context=None):
    marker = root / "signal"
    marker.unlink(missing_ok=True)
    revoked = root / "signal.revoked"
    late = root / "signal.late"
    revoked.unlink(missing_ok=True)
    late.unlink(missing_ok=True)
    events, errors = [], []
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(4)
        listener.settimeout(12)
        port = listener.getsockname()[1]
        def server():
            try:
                raw, peer = listener.accept()
                assert peer[0] == "127.0.0.1" and peer[1]
                events.append(("accepted", peer[1]))
                raw.settimeout(9)
                with raw:
                    sock = raw
                    try:
                        if context:
                            sock = context.wrap_socket(raw, server_side=True, suppress_ragged_eofs=False)
                        if scenario == "reject":
                            assert sock.recv(1) == b"", "TLS rejection leaked app data"
                            events.append("tls-reject")
                            return
                        for b in b"\xff\xfb\x01\xff\xfd\x1f":
                            sock.sendall(bytes([b])); time.sleep(.01)
                        assert read_exact(sock, 6) == b"\xff\xfe\x01\xff\xfc\x1f", "unexpected negotiation"
                        events.append("refusal-only")
                        sock.sendall(b"\xff\xfa\x18\x01\xff\xf0\x1b[32mready\x1b[0m!\r\n")
                        expected = b"fixture\xff\xff line\r\n"
                        assert read_exact(sock, len(expected)) == expected, "nonexact explicit command"
                        events.append("line")
                        sock.sendall(b"a"*70000+b"done\r\n")
                        if scenario == "inflight":
                            time.sleep(.3); marker.touch()
                        if context:
                            try:
                                value = sock.recv(1)
                            except ssl.SSLEOFError:
                                pass
                            else:
                                raise AssertionError(f"expected abrupt TLS EOF, got {len(value)} bytes/clean notify")
                        else:
                            assert sock.recv(1) == b"", "unexpected late reply/command"
                        events.append("abrupt-eof")
                        deadline = time.monotonic() + 8
                        while not revoked.exists():
                            assert time.monotonic() < deadline, "native sticky revoke receipt absent"
                            time.sleep(.005)
                        events.append("native-revoked")
                        try:
                            sock.sendall(b"late\r\n")
                        except (OSError, ssl.SSLError):
                            pass
                        events.append("late-attempt")
                        late.write_text("attempted")
                    except (ssl.SSLError, ConnectionResetError) as e:
                        if scenario != "reject":
                            raise
                        events.append("tls-reject")
                    finally:
                        sock.close()
            except BaseException as e:
                errors.append(repr(e))
        if scenario != "preflight":
            thread = threading.Thread(target=server)
            thread.start()
        try:
            result = subprocess.run([str(test), str(port), "tls" if context else "plain", scenario, str(marker)],
                                    capture_output=True, text=True, timeout=22)
            print(result.stdout.strip(), result.stderr.strip(), flush=True)
            assert result.returncode == 0, (scenario, result.returncode, result.stderr)
        finally:
            if scenario != "preflight":
                thread.join(14)
                assert not thread.is_alive(), "owned server did not stop"
        assert not errors, (scenario, errors, events)
        listener.settimeout(.3)
        try:
            extra, _ = listener.accept()
        except socket.timeout:
            pass
        else:
            extra.close()
            raise AssertionError("extra connection/reconnect")
        if scenario == "preflight":
            assert not events
        else:
            assert f"source port={events[0][1]}" in result.stdout, (events, result.stdout)
            expected = ["tls-reject"] if scenario == "reject" else ["refusal-only", "line", "abrupt-eof", "native-revoked", "late-attempt"]
            assert events[1:] == expected, (scenario, events)
        print("PASS independent Telnet", scenario, "TLS" if context else "plain", events, flush=True)

with tempfile.TemporaryDirectory(prefix="contour-scoped-telnet-") as directory:
    root = pathlib.Path(directory)
    trusted, der, thumb = cert(root, "correct", "127.0.0.1")
    wrong, wrong_der, wrong_thumb = cert(root, "wrong", "127.0.0.2")
    imported = []
    try:
        run(root, "preflight")
        run(root, "idle")
        run(root, "inflight")
        run(root, "reject", trusted)
        for file, fingerprint in ((der, thumb), (wrong_der, wrong_thumb)):
            subprocess.run(["certutil", "-f", "-addstore", "Root", str(file)], check=True, timeout=15)
            imported.append(fingerprint)
        run(root, "reject", wrong)
        run(root, "idle", trusted)
        run(root, "inflight", trusted)
    finally:
        for fingerprint in reversed(imported):
            subprocess.run(["certutil", "-delstore", "Root", fingerprint], check=True, timeout=15)
print("PASS seven independent native scoped console cases, no automatic login/fallback/reconnect")
