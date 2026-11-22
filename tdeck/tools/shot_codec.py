#!/usr/bin/env python3
"""SHOT protocol helpers shared by tools/screenshot.py, ser_shell.py and device_test.py.

The board answers "SHOT" with one text line "SHOT <w> <h> <bpp>\\n" and then
exactly w*h*bpp body bytes. For bpp 2 the body is the LGFX sprite back buffer as
RGB565 in big-endian (swap565) byte order: the pixel value is
v = (b0 << 8) | b1. Pass le=True only to read an old little-endian dump.

This module has no pyserial dependency, so it can be tested without a board.
"""
import os
import struct
import zlib


def rgb565_to_rgb888(body, w, h, le=False):
    """Decode w*h RGB565 pixels from `body` into packed RGB888 bytes (3 per pixel)."""
    n = w * h
    if len(body) < 2 * n:
        raise ValueError("body has %d bytes, need %d" % (len(body), 2 * n))
    out = bytearray(3 * n)
    j = 0
    for i in range(0, 2 * n, 2):
        if le:
            v = body[i] | (body[i + 1] << 8)
        else:
            v = (body[i] << 8) | body[i + 1]
        out[j] = ((v >> 11) & 0x1F) * 255 // 31
        out[j + 1] = ((v >> 5) & 0x3F) * 255 // 63
        out[j + 2] = (v & 0x1F) * 255 // 31
        j += 3
    return bytes(out)


def shot_to_rgb(body, w, h, bpp, le=False):
    """Packed RGB888 bytes for a SHOT body. bpp 2 = RGB565, bpp 3 = RGB888 as sent."""
    if bpp == 2:
        return rgb565_to_rgb888(body, w, h, le)
    if bpp == 3:
        if len(body) < 3 * w * h:
            raise ValueError("body has %d bytes, need %d" % (len(body), 3 * w * h))
        return bytes(body[:3 * w * h])
    raise ValueError("unsupported SHOT bpp %d" % bpp)


class ShotParser:
    """Incremental parser for one SHOT reply.

    feed() takes the bytes as they arrive and returns True once the whole body
    is in. Log text printed before the header goes to `log`; bytes that follow
    the body go to `leftover`. Both are ordinary log text, not frame data.
    """

    MAX_PARTIAL_LINE = 512

    def __init__(self):
        self.header = None        # (w, h, bpp) once the header line is complete
        self.body = bytearray()   # frame bytes, exactly w*h*bpp when done
        self.log = bytearray()    # text before the header line
        self.leftover = b""       # bytes received after the body
        self.done = False
        self._pending = b""       # partial line while the header is still unseen
        self._need = 0

    def feed(self, data):
        if self.done:
            self.leftover += bytes(data)
            return True
        if self.header is None:
            buf = self._pending + bytes(data)
            while True:
                nl = buf.find(b"\n")
                if nl < 0:
                    break
                line = buf[:nl].strip()
                buf = buf[nl + 1:]
                if line.startswith(b"SHOT "):
                    parts = line.split()
                    if len(parts) < 4:
                        raise ValueError("bad SHOT header: %r" % line)
                    w, h, bpp = int(parts[1]), int(parts[2]), int(parts[3])
                    if bpp not in (2, 3):
                        raise ValueError("unsupported SHOT bpp %d" % bpp)
                    self.header = (w, h, bpp)
                    self._need = w * h * bpp
                    self._pending = b""
                    return self._take(buf)
                self.log += line + b"\n"
            if len(buf) > self.MAX_PARTIAL_LINE:
                # Not a header line and no newline in sight: keep it as log text.
                self.log += buf
                buf = b""
            self._pending = buf
            return False
        return self._take(bytes(data))

    def _take(self, buf):
        need = self._need - len(self.body)
        self.body += buf[:need]
        if len(self.body) >= self._need:
            self.leftover = bytes(buf[need:])
            self.done = True
            return True
        return False


def write_png(path, w, h, rgb):
    """Write packed RGB888 bytes (w*h*3) as an 8-bit RGB PNG (filter type 0)."""
    if len(rgb) != w * h * 3:
        raise ValueError("rgb has %d bytes, expected %d" % (len(rgb), w * h * 3))
    stride = w * 3
    raw = b"".join(b"\x00" + bytes(rgb[y * stride:(y + 1) * stride]) for y in range(h))

    def chunk(typ, data):
        c = typ + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    d = os.path.dirname(os.path.abspath(path))
    os.makedirs(d, exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def contact_sheet(tiles, cols=3, gap=4, bg=(48, 48, 48)):
    """Tile frames into one image, row-major, `cols` per row.

    `tiles` is a list of (w, h, rgb) with packed RGB888 pixels. Cells are as big
    as the largest tile; smaller tiles sit in the top-left of their cell.
    Returns (W, H, rgb).
    """
    if not tiles:
        raise ValueError("no tiles")
    cw = max(t[0] for t in tiles)
    ch = max(t[1] for t in tiles)
    rows = (len(tiles) + cols - 1) // cols
    W = cols * cw + (cols + 1) * gap
    H = rows * ch + (rows + 1) * gap
    canvas = bytearray(bytes(bg) * (W * H))
    for k, (w, h, rgb) in enumerate(tiles):
        if len(rgb) != w * h * 3:
            raise ValueError("tile %d: rgb has %d bytes, expected %d" % (k, len(rgb), w * h * 3))
        r, c = divmod(k, cols)
        x0 = gap + c * (cw + gap)
        y0 = gap + r * (ch + gap)
        stride = w * 3
        for y in range(h):
            dst = ((y0 + y) * W + x0) * 3
            canvas[dst:dst + stride] = rgb[y * stride:(y + 1) * stride]
    return W, H, bytes(canvas)
