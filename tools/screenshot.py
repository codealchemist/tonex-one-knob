#!/usr/bin/env python3
"""Drive the dev-mode console and save screenshots as PNG (stdlib only).

Each STEP is KEYS=NAME: the console keys to send first (may be empty), then
a screenshot saved as OUTDIR/NAME.png. Example:

    tools/screenshot.py /dev/cu.usbmodem14401 =home ']]'=gear p=slot_a

Keys: [ ] turn, { } fast turn, p press, P long press, b back, B bypass.
"""
import argparse
import base64
import os
import select
import struct
import sys
import termios
import time
import zlib


def open_port(path):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd)
    a[4] = a[5] = termios.B115200
    a[3] &= ~(termios.ICANON | termios.ECHO)
    termios.tcsetattr(fd, termios.TCSANOW, a)
    return fd


def read_for(fd, seconds, until=None):
    buf = b""
    end = time.time() + seconds
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.05)
        if r:
            try:
                buf += os.read(fd, 65536)
            except BlockingIOError:
                pass
            if until and until in buf:
                break
    return buf


def png(path, w, h, rgb565_rows):
    raw = bytearray()
    for row in rgb565_rows:
        raw.append(0)
        for i in range(0, w * 2, 2):
            v = row[i] | (row[i + 1] << 8)
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            raw += bytes(((r * 255 + 15) // 31, (g * 255 + 31) // 63, (b * 255 + 15) // 31))

    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(data)


def capture(fd):
    os.write(fd, b"s")
    buf = read_for(fd, 10, until=b"SCREENSHOT END")
    text = buf.decode(errors="replace").splitlines()
    try:
        start = next(i for i, l in enumerate(text) if l.startswith("SCREENSHOT BEGIN"))
    except StopIteration:
        raise SystemExit("no screenshot in console output")
    _, _, w, h = text[start].split()
    w, h = int(w), int(h)
    # Log lines from other tasks can land between the rows: keep only lines
    # that are a whole row of base64.
    row_len = 4 * ((w * 2 + 2) // 3)
    b64 = set(b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=")
    rows = []
    for l in text[start + 1 :]:
        if l.startswith("SCREENSHOT END") or len(rows) == h:
            break
        if len(l) == row_len and set(l.encode()) <= b64:
            rows.append(base64.b64decode(l))
    if len(rows) != h or any(len(r) < w * 2 for r in rows):
        raise SystemExit("truncated screenshot")
    return w, h, rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port")
    ap.add_argument("steps", nargs="+", metavar="KEYS=NAME")
    ap.add_argument("--out", default="shots")
    ap.add_argument("--settle", type=float, default=0.7, help="seconds to wait after keys")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    fd = open_port(args.port)
    read_for(fd, 0.3)
    for step in args.steps:
        keys, _, name = step.rpartition("=")
        for k in keys:
            os.write(fd, k.encode())
            time.sleep(0.12)
        read_for(fd, args.settle)
        w, h, rows = capture(fd)
        path = os.path.join(args.out, name + ".png")
        png(path, w, h, rows)
        print(path)


if __name__ == "__main__":
    sys.exit(main())
