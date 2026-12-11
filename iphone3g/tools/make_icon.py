#!/usr/bin/env python3
"""Generate App/Resources/Icon.png: a 57x57 red rounded square with a white play triangle.

Standard library only (zlib + struct). Re-run after changing the design:

    python3 iphone3g/tools/make_icon.py
"""

import os
import struct
import zlib

SIZE = 57          # iPhone 3G home-screen icon
SUPERSAMPLE = 4    # samples per axis for anti-aliasing
RADIUS = 12.0      # corner radius in pixels
TOP = (0xF0, 0x44, 0x34)
BOTTOM = (0xB0, 0x16, 0x1E)
WHITE = (0xFF, 0xFF, 0xFF)
# Play triangle (pointing right), in icon pixel coordinates.
TRI = ((21.0, 16.0), (21.0, 41.0), (44.0, 28.5))


def in_rounded_square(x, y):
    cx = min(max(x, RADIUS), SIZE - RADIUS)
    cy = min(max(y, RADIUS), SIZE - RADIUS)
    dx, dy = x - cx, y - cy
    return dx * dx + dy * dy <= RADIUS * RADIUS


def in_triangle(x, y):
    def edge(a, b):
        return (x - b[0]) * (a[1] - b[1]) - (a[0] - b[0]) * (y - b[1])
    d1 = edge(TRI[0], TRI[1])
    d2 = edge(TRI[1], TRI[2])
    d3 = edge(TRI[2], TRI[0])
    has_neg = d1 < 0 or d2 < 0 or d3 < 0
    has_pos = d1 > 0 or d2 > 0 or d3 > 0
    return not (has_neg and has_pos)


def mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def pixel(px, py):
    """Return (r, g, b, a) for pixel (px, py), anti-aliased by supersampling."""
    n = SUPERSAMPLE * SUPERSAMPLE
    inside = 0
    white = 0
    for sy in range(SUPERSAMPLE):
        for sx in range(SUPERSAMPLE):
            x = px + (sx + 0.5) / SUPERSAMPLE
            y = py + (sy + 0.5) / SUPERSAMPLE
            if in_rounded_square(x, y):
                inside += 1
                if in_triangle(x, y):
                    white += 1
    if inside == 0:
        return (0, 0, 0, 0)
    background = mix(TOP, BOTTOM, (py + 0.5) / SIZE)
    r, g, b = mix(background, WHITE, white / float(inside))
    return (r, g, b, int(round(255 * inside / n)))


def png_bytes(width, height, rows):
    raw = bytearray()
    for row in rows:
        raw.append(0)  # filter type: none
        for r, g, b, a in row:
            raw.extend((r, g, b, a))

    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)  # 8-bit RGBA
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.normpath(os.path.join(here, "..", "App", "Resources", "Icon.png"))
    rows = [[pixel(x, y) for x in range(SIZE)] for y in range(SIZE)]
    data = png_bytes(SIZE, SIZE, rows)
    with open(out, "wb") as f:
        f.write(data)
    print("wrote %s (%d bytes, %dx%d RGBA)" % (out, len(data), SIZE, SIZE))


if __name__ == "__main__":
    main()
