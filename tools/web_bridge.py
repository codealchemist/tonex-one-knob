#!/usr/bin/env python3
"""Run the phone app on this computer against the real firmware (stdlib only).

Serves the built app (web/dist/index.html) at http://localhost:PORT/ and bridges its WebSocket
(/ws) to the knob's serial console JSON API ('@'-prefixed lines, see
src/net/api.h). Same app, same firmware code path as Wi-Fi, without
joining the knob's access point.

    python3 -I tools/web_bridge.py /dev/cu.usbmodem14401 [--port 8780]

Listens on 127.0.0.1 only.
"""
import argparse
import base64
import hashlib
import os
import select
import socket
import struct
import sys
import termios
import threading

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

clients = set()
clients_lock = threading.Lock()


def open_serial(path):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
    a = termios.tcgetattr(fd)
    a[4] = a[5] = termios.B115200
    a[3] &= ~(termios.ICANON | termios.ECHO)
    a[0] &= ~(termios.ICRNL | termios.IXON)
    a[1] &= ~termios.OPOST
    termios.tcsetattr(fd, termios.TCSANOW, a)
    return fd


def ws_frame(text):
    data = text.encode()
    n = len(data)
    if n < 126:
        head = struct.pack("!BB", 0x81, n)
    elif n < 65536:
        head = struct.pack("!BBH", 0x81, 126, n)
    else:
        head = struct.pack("!BBQ", 0x81, 127, n)
    return head + data


def recv_exact(sock, n):
    buf = b""
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError
        buf += chunk
    return buf


def ws_read(sock):
    b1, b2 = recv_exact(sock, 2)
    op, n = b1 & 0x0F, b2 & 0x7F
    if n == 126:
        n = struct.unpack("!H", recv_exact(sock, 2))[0]
    elif n == 127:
        n = struct.unpack("!Q", recv_exact(sock, 8))[0]
    if n > 65536:
        raise ConnectionError
    mask = recv_exact(sock, 4) if b2 & 0x80 else b"\0\0\0\0"
    data = bytes(c ^ mask[i % 4] for i, c in enumerate(recv_exact(sock, n)))
    return op, data


def serial_reader(fd):
    buf = b""
    while True:
        r, _, _ = select.select([fd], [], [], 0.5)
        if not r:
            continue
        buf += os.read(fd, 65536)
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            line = line.rstrip(b"\r")
            if line.startswith(b"@{"):
                frame = ws_frame(line[1:].decode(errors="replace"))
                with clients_lock:
                    for c in list(clients):
                        try:
                            c.sendall(frame)
                        except OSError:
                            clients.discard(c)


def handle(sock, serial_fd, serial_lock):
    try:
        req = b""
        while b"\r\n\r\n" not in req:
            chunk = sock.recv(4096)
            if not chunk or len(req) > 16384:
                return
            req += chunk
        head = req.split(b"\r\n\r\n", 1)[0].decode(errors="replace").split("\r\n")
        path = head[0].split(" ")[1] if len(head[0].split(" ")) > 1 else "/"
        hdrs = {h.split(":", 1)[0].strip().lower(): h.split(":", 1)[1].strip() for h in head[1:] if ":" in h}
        if path == "/ws" and hdrs.get("upgrade", "").lower() == "websocket":
            key = hdrs.get("sec-websocket-key", "")
            acc = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
            sock.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          "Sec-WebSocket-Accept: %s\r\n\r\n" % acc).encode())
            with clients_lock:
                clients.add(sock)
            while True:
                op, data = ws_read(sock)
                if op == 8:
                    return
                if op == 1 and b"\n" not in data:
                    with serial_lock:
                        os.write(serial_fd, b"@" + data + b"\n")
        elif path.split("?")[0].split("#")[0] == "/":
            body = open(os.path.join(ROOT, "web", "dist", "index.html"), "rb").read()
            sock.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-cache\r\n"
                         b"Content-Length: " + str(len(body)).encode() + b"\r\nConnection: close\r\n\r\n" + body)
        else:
            sock.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
    except (ConnectionError, OSError):
        pass
    finally:
        with clients_lock:
            clients.discard(sock)
        sock.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("serial")
    ap.add_argument("--port", type=int, default=8780)
    args = ap.parse_args()
    fd = open_serial(args.serial)
    lock = threading.Lock()
    threading.Thread(target=serial_reader, args=(fd,), daemon=True).start()
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", args.port))
    srv.listen(8)
    print("web_bridge: http://localhost:%d/  <->  %s" % (args.port, args.serial), flush=True)
    while True:
        s, _ = srv.accept()
        threading.Thread(target=handle, args=(s, fd, lock), daemon=True).start()


if __name__ == "__main__":
    sys.exit(main())
