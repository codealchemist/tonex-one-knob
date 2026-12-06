#!/usr/bin/env python3
"""Draws the phone app's icons into web/public/icons/ (stdlib only).

    python3 -I tools/make_icons.py

A knob: accent ring, dark body, white pointer, and the three slot colours
as dots below it. Shapes are signed distance functions with one-pixel
anti-aliasing, written as PNG with zlib. Writes:

  icon-192.png, icon-512.png   rounded square, "any" purpose
  maskable-512.png             full bleed, artwork inside the 80 % safe zone
  apple-touch-icon.png         180 px full bleed (iOS rounds it)
  icon.svg                     the same drawing, for the browser tab
"""
import math
import os
import struct
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "web", "public", "icons")

BG = 0x0B0D11
RING = 0x22D3EE
BODY = 0x1C212B
POINTER = 0xFFFFFF
SLOTS = [0xFF7A1A, 0x29A8FF, 0xB57BFF]

# All in units of the icon's width, centre (0.5, 0.5).
RING_R, RING_W = 0.30, 0.045
BODY_R = 0.245
PTR_ANGLE = math.radians(40)  # clockwise from straight up
PTR_FROM, PTR_TO, PTR_W = 0.07, 0.195, 0.05
DOT_R, DOT_RING = 0.026, 0.37
DOT_ANGLES = [math.radians(a) for a in (205, 180, 155)]  # clockwise from up: bottom arc
CORNER = 0.22


def polar(r, a):
    return 0.5 + r * math.sin(a), 0.5 - r * math.cos(a)


def d_circle(x, y, cx, cy, r):
    return math.hypot(x - cx, y - cy) - r


def d_capsule(x, y, ax, ay, bx, by, r):
    px, py, vx, vy = x - ax, y - ay, bx - ax, by - ay
    t = max(0.0, min(1.0, (px * vx + py * vy) / (vx * vx + vy * vy)))
    return math.hypot(px - vx * t, py - vy * t) - r


def d_round_rect(x, y, r):
    qx = abs(x - 0.5) - (0.5 - r)
    qy = abs(y - 0.5) - (0.5 - r)
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def layers(rounded):
    """(colour, distance function) from back to front."""
    ax, ay = polar(PTR_FROM, PTR_ANGLE)
    bx, by = polar(PTR_TO, PTR_ANGLE)
    out = [(BG, (lambda x, y: d_round_rect(x, y, CORNER)) if rounded else (lambda x, y: -1.0))]
    out.append((RING, lambda x, y: abs(d_circle(x, y, 0.5, 0.5, RING_R)) - RING_W / 2))
    out.append((BODY, lambda x, y: d_circle(x, y, 0.5, 0.5, BODY_R)))
    out.append((POINTER, lambda x, y: d_capsule(x, y, ax, ay, bx, by, PTR_W / 2)))
    for c, a in zip(SLOTS, DOT_ANGLES):
        cx, cy = polar(DOT_RING, a)
        out.append((c, lambda x, y, cx=cx, cy=cy: d_circle(x, y, cx, cy, DOT_R)))
    return out


def render(size, rounded):
    shapes = layers(rounded)
    px = 1.0 / size
    rows = []
    for j in range(size):
        y = (j + 0.5) * px
        row = bytearray(b"\0")  # filter: none
        for i in range(size):
            x = (i + 0.5) * px
            r = g = b = 0.0
            alpha = 0.0
            for col, d in shapes:
                cov = max(0.0, min(1.0, 0.5 - d(x, y) / px))
                if cov <= 0:
                    continue
                cr, cg, cb = (col >> 16) / 255, ((col >> 8) & 255) / 255, (col & 255) / 255
                # premultiplied "over"
                r = cr * cov + r * (1 - cov)
                g = cg * cov + g * (1 - cov)
                b = cb * cov + b * (1 - cov)
                alpha = cov + alpha * (1 - cov)
            if alpha > 0:
                row += bytes((round(r / alpha * 255), round(g / alpha * 255), round(b / alpha * 255), round(alpha * 255)))
            else:
                row += b"\0\0\0\0"
        rows.append(bytes(row))
    return rows


def png(path, size, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)  # 8-bit RGBA
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(data)


def svg():
    hexc = lambda c: "#%06x" % c  # noqa: E731
    s = 100
    ax, ay = polar(PTR_FROM, PTR_ANGLE)
    bx, by = polar(PTR_TO, PTR_ANGLE)
    parts = [
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">',
        '<rect width="100" height="100" rx="%g" fill="%s"/>' % (CORNER * s, hexc(BG)),
        '<circle cx="50" cy="50" r="%g" fill="none" stroke="%s" stroke-width="%g"/>' % (RING_R * s, hexc(RING), RING_W * s),
        '<circle cx="50" cy="50" r="%g" fill="%s"/>' % (BODY_R * s, hexc(BODY)),
        '<line x1="%.2f" y1="%.2f" x2="%.2f" y2="%.2f" stroke="%s" stroke-width="%g" stroke-linecap="round"/>'
        % (ax * s, ay * s, bx * s, by * s, hexc(POINTER), PTR_W * s),
    ]
    for c, a in zip(SLOTS, DOT_ANGLES):
        cx, cy = polar(DOT_RING, a)
        parts.append('<circle cx="%.2f" cy="%.2f" r="%g" fill="%s"/>' % (cx * s, cy * s, DOT_R * s, hexc(c)))
    parts.append("</svg>\n")
    return "".join(parts)


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, size, rounded in [("icon-192.png", 192, True), ("icon-512.png", 512, True),
                                ("maskable-512.png", 512, False), ("apple-touch-icon.png", 180, False)]:
        png(os.path.join(OUT, name), size, render(size, rounded))
        print("make_icons:", name)
    with open(os.path.join(OUT, "icon.svg"), "w") as f:
        f.write(svg())
    print("make_icons: icon.svg")


if __name__ == "__main__":
    main()
