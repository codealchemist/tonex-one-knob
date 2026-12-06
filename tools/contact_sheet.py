#!/usr/bin/env python3
"""Tile PNGs written by tools/screenshot.py into one image (stdlib only).

    tools/contact_sheet.py OUT.png IN1.png IN2.png ...
"""
import struct
import sys
import zlib


def read_png(path):
    d = open(path, "rb").read()
    i, idat = 8, b""
    while i < len(d):
        n = struct.unpack(">I", d[i : i + 4])[0]
        t, c = d[i + 4 : i + 8], d[i + 8 : i + 8 + n]
        if t == b"IHDR":
            w, h = struct.unpack(">II", c[:8])
        elif t == b"IDAT":
            idat += c
        i += 12 + n
    raw = zlib.decompress(idat)  # our own files: filter 0, RGB8
    return w, h, [raw[y * (w * 3 + 1) + 1 : (y + 1) * (w * 3 + 1)] for y in range(h)]


def main():
    out, files = sys.argv[1], sys.argv[2:]
    imgs = [read_png(f) for f in files]
    W, H, gap, cols = imgs[0][0], imgs[0][1], 6, 2
    rows = (len(imgs) + cols - 1) // cols
    tw, th = cols * W + (cols + 1) * gap, rows * H + (rows + 1) * gap
    cv = [bytearray(b"\x60\x60\x60" * tw) for _ in range(th)]
    for k, (w, h, px) in enumerate(imgs):
        ox, oy = gap + (k % cols) * (W + gap), gap + (k // cols) * (H + gap)
        for y in range(h):
            cv[oy + y][ox * 3 : (ox + w) * 3] = px[y]
    raw = b"".join(b"\0" + bytes(r) for r in cv)
    ch = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    with open(out, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", tw, th, 8, 2, 0, 0, 0))
                + ch(b"IDAT", zlib.compress(raw, 9)) + ch(b"IEND", b""))


if __name__ == "__main__":
    main()
