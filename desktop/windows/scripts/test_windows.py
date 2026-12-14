"""Run Windows CTest with an ephemeral untrusted TLS loopback fixture.
No certificate is installed in any trust store. The private key is test-only,
generated in a temporary directory and deleted after the run.
"""
import http.server
import os
from pathlib import Path
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading

build = Path(sys.argv[1]).resolve()
config = sys.argv[2] if len(sys.argv) > 2 else "Release"
openssl = shutil.which("openssl")
if not openssl:
    candidate = Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "Git/usr/bin/openssl.exe"
    if candidate.is_file():
        openssl = str(candidate)
if not openssl:
    raise SystemExit("OpenSSL needed only for the test fixture, not the app")
with tempfile.TemporaryDirectory(prefix="contour-tls-test-") as directory:
    root = Path(directory)
    cert, key = root / "cert.pem", root / "test-key.pem"
    subprocess.run([openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-keyout", str(key), "-out", str(cert), "-days", "1",
                    "-subj", "/CN=localhost"], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.end_headers()
            self.wfile.write(b"test-only untrusted TLS")
        def log_message(self, *_):
            pass
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    server.socket = context.wrap_socket(server.socket, server_side=True)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    environment = os.environ.copy()
    environment["CONTOUR_TEST_TLS_URL"] = f"https://localhost:{server.server_port}/"
    try:
        result = subprocess.run(["ctest", "--test-dir", str(build), "-C", config,
                                 "--output-on-failure", "--output-junit", str(build / "ctest-results.xml")],
                                env=environment)
    finally:
        server.shutdown()
        server.server_close()
        thread.join(timeout=5)
    raise SystemExit(result.returncode)
