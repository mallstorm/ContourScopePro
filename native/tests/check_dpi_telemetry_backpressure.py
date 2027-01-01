"""Owned loopback: a full telemetry pipe must never stall actual SOCKS traffic."""
import concurrent.futures
import fcntl
import os
import socket
import struct
import subprocess
import sys
import threading
import time

BINARY = sys.argv[1]
HOST = "127.0.0.1"


def exact(sock, count):
    data = b""
    while len(data) < count:
        part = sock.recv(count - len(data))
        if not part:
            raise RuntimeError("unexpected EOF")
        data += part
    return data


def echo(client):
    with client:
        while True:
            part = client.recv(4096)
            if not part:
                return
            client.sendall(part)


def exchange(proxy, target, data):
    with socket.create_connection((HOST, proxy), timeout=2) as sock:
        sock.sendall(b"\x05\x01\x00")
        assert exact(sock, 2) == b"\x05\x00", "SOCKS is blocked by telemetry"
        sock.sendall(b"\x05\x01\x00\x01" + socket.inet_aton(HOST) + struct.pack("!H", target))
        header = exact(sock, 4)
        assert header == b"\x05\x00\x00\x01", header
        exact(sock, 6)
        sock.sendall(data)
        assert exact(sock, len(data)) == data, "forwarded payload changed"
    return len(data)


with socket.socket() as allocation:
    allocation.bind((HOST, 0))
    proxy = allocation.getsockname()[1]

with socket.socket() as server:
    server.bind((HOST, 0))
    server.listen(16)
    target = server.getsockname()[1]

    def accept():
        while True:
            try:
                client, _ = server.accept()
            except OSError:
                return
            threading.Thread(target=echo, args=(client,), daemon=True).start()

    threading.Thread(target=accept, daemon=True).start()

    read_fd, write_fd = os.pipe()
    fcntl.fcntl(write_fd, fcntl.F_SETPIPE_SZ, 4096)
    os.set_blocking(write_fd, False)
    # Deterministically emulate a paused Android log consumer, without waiting
    # for minutes of periodic reports. No telemetry reader exists at all yet.
    while True:
        try:
            os.write(write_fd, b"x" * 4095 + b"\n")
        except BlockingIOError:
            break
    os.set_blocking(write_fd, True)
    proc = subprocess.Popen(
        [BINARY, "-i127.0.0.1", f"-p{proxy}"],
        stdout=subprocess.DEVNULL, stderr=write_fd,
        env={**os.environ, "CONTOUR_TRAFFIC": "1"},
    )
    os.close(write_fd)
    try:
        for _ in range(100):
            if proc.poll() is not None:
                raise RuntimeError("DPI subprocess exited")
            try:
                with socket.create_connection((HOST, proxy), timeout=.1):
                    break
            except OSError:
                time.sleep(.02)
        else:
            raise RuntimeError("DPI listener absent")

        # Traffic must continue after multiple timer ticks and with concurrent
        # connections, even while every report has nowhere to go.
        total = 0
        for batch in range(3):
            with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
                total += sum(pool.map(
                    lambda i: exchange(proxy, target, bytes([i + 1]) * (1024 + i)),
                    range(4),
                ))
            time.sleep(1.1)

        # Once the reader catches up, the next cumulative report must include
        # the transferred bytes missed during dropped samples.
        os.set_blocking(read_fd, False)
        collected = b""
        deadline = time.monotonic() + 4
        expected = f"CONTOUR_TRAFFIC_V1 {total} {total}".encode()
        while time.monotonic() < deadline:
            try:
                collected += os.read(read_fd, 8192)
            except BlockingIOError:
                pass
            if expected in collected.splitlines():
                break
            time.sleep(.05)
        else:
            raise AssertionError(f"missing cumulative report {expected!r}")

        # Closed reader is also not a data-plane fault.
        os.close(read_fd)
        read_fd = -1
        time.sleep(1.1)
        exchange(proxy, target, b"still-working")
        assert proc.poll() is None
        print(f"Full/closed telemetry pipe: {total} bytes each direction, recovered counters, SOCKS stayed live")
    finally:
        if read_fd != -1:
            os.close(read_fd)
        proc.terminate()
        try:
            proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
