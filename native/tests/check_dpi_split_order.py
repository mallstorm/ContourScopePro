"""Real native SOCKS on owned loopback; TLS hello has a real SNI, no WAN."""
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time

HOST = "127.0.0.1"
BINARY = sys.argv[1]


def exact(sock, count):
    data = b""
    while len(data) < count:
        chunk = sock.recv(count - len(data))
        if not chunk:
            raise RuntimeError("unexpected EOF")
        data += chunk
    return data


def once(args, hello):
    with socket.socket() as target:
        target.bind((HOST, 0))
        target.listen(1)
        target.settimeout(5)
        outcome = []

        def receive():
            try:
                client, _ = target.accept()
                with client:
                    client.settimeout(5)
                    data = exact(client, len(hello))
                    outcome.append(data)
                    client.sendall(b"ok")
            except Exception as exc:
                outcome.append(exc)

        thread = threading.Thread(target=receive, daemon=True)
        thread.start()
        with socket.socket() as reservation:
            reservation.bind((HOST, 0))
            port = reservation.getsockname()[1]
        with tempfile.TemporaryFile() as logs:
            process = subprocess.Popen(
                [BINARY, "-i127.0.0.1", f"-p{port}", "-x1", *args],
                stdout=logs, stderr=logs,
            )
            try:
                for _ in range(100):
                    if process.poll() is not None:
                        raise RuntimeError("DPI process exited")
                    try:
                        sock = socket.create_connection((HOST, port), timeout=.1)
                        break
                    except OSError:
                        time.sleep(.02)
                else:
                    raise RuntimeError("DPI listener absent")
                with sock:
                    sock.settimeout(5)
                    sock.sendall(b"\x05\x01\x00")
                    assert exact(sock, 2) == b"\x05\x00"
                    sock.sendall(b"\x05\x01\x00\x01" + socket.inet_aton(HOST) + struct.pack("!H", target.getsockname()[1]))
                    assert exact(sock, 4) == b"\x05\x00\x00\x01"
                    exact(sock, 6)
                    sock.sendall(hello)
                    assert exact(sock, 2) == b"ok"
                thread.join(timeout=5)
                assert outcome == [hello], repr(outcome)
            finally:
                process.terminate()
                try:
                    process.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            logs.seek(0)
            return logs.read().decode(errors="replace")


inbio, outbio = ssl.MemoryBIO(), ssl.MemoryBIO()
sslobj = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT).wrap_bio(inbio, outbio, server_hostname="control.example")
try:
    sslobj.do_handshake()
except ssl.SSLWantReadError:
    pass
hello = outbio.read()
assert b"control.example" in hello
# The same positional problem as the reported fake preset, without sending
# any fake packet. The native engine must report the descending offset.
bad = once(["-s-1", "-s1+s"], hello)
assert "split cancel: pos=" in bad, bad
good = once(["-s1+s", "-s3+s"], hello)
assert "split cancel: pos=" not in good, good
assert good.count("split: pos=") >= 2, good
print("Native split position fixture: descending split warned, but BOTH paths forwarded identical ClientHello and returned reply")
