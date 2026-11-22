#!/usr/bin/env python3
"""Capture the T-Deck screen over serial (SHOT protocol) to a PNG.

Usage:
  python tools/screenshot.py COM24 out.png              # SHOT, big-endian RGB565 (default)
  python tools/screenshot.py COM24 out.png --le         # legacy little-endian decode
  python tools/screenshot.py COM24 out.png --reset      # esptool hard reset, then SHOT
  python tools/screenshot.py --raw dump.bin out.png [--width 320 --height 240 --bpp 2] [--le]

SHOT dumps the LGFX sprite back buffer as RGB565 in big-endian (swap565) order:
pixel value v = (b0 << 8) | b1. The port is opened with DTR and RTS low, so
opening it never resets the board. Only --reset reboots, through esptool.
"""
import argparse
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import shot_codec  # noqa: E402
from ser_shell import esptool_reset, open_port_retry  # noqa: E402

BOOT_WAIT_S = 6.0   # time for the firmware to reach its loop after a reset


def capture_serial(port, baud=115200, timeout=30.0, reset=False, le=False):
    """Return (w, h, rgb) for one SHOT reply, with packed RGB888 pixels."""
    if reset:
        esptool_reset(port)          # the port must not be open while esptool runs
        time.sleep(BOOT_WAIT_S)
    ser = open_port_retry(port, baud, timeout=0.2)
    try:
        ser.reset_input_buffer()
        ser.write(b"SHOT\n")
        ser.flush()
        parser = shot_codec.ShotParser()
        deadline = time.time() + timeout
        while not parser.done and time.time() < deadline:
            chunk = ser.read(4096)
            if chunk:
                parser.feed(chunk)
    finally:
        ser.close()
    if not parser.done:
        raise RuntimeError("SHOT incomplete after %.0f s: header=%s, body %d bytes"
                           % (timeout, parser.header, len(parser.body)))
    w, h, bpp = parser.header
    return w, h, shot_codec.shot_to_rgb(parser.body, w, h, bpp, le)


def main():
    ap = argparse.ArgumentParser(description="SHOT screenshot of the T-Deck to PNG.")
    ap.add_argument("paths", nargs="*", help="COMx out.png  (or out.png with --raw)")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--timeout", type=float, default=30.0, help="seconds for the whole SHOT reply")
    ap.add_argument("--raw", default=None, help="convert a raw body dump instead of using serial")
    ap.add_argument("--width", type=int, default=320)
    ap.add_argument("--height", type=int, default=240)
    ap.add_argument("--bpp", type=int, default=2)
    ap.add_argument("--le", action="store_true",
                    help="decode RGB565 as little-endian (legacy captures)")
    ap.add_argument("--reset", action="store_true",
                    help="hard-reset the board with esptool before the SHOT")
    ap.add_argument("--be", action="store_true", help=argparse.SUPPRESS)       # default
    ap.add_argument("--no-reset", action="store_true", help=argparse.SUPPRESS)  # default
    args = ap.parse_args()

    if args.raw:
        out = args.paths[0] if args.paths else "shot.png"
        with open(args.raw, "rb") as f:
            data = f.read()
        w, h, bpp = args.width, args.height, args.bpp
        n = w * h * bpp
        if len(data) < n:
            print("raw file too small: %d / %d" % (len(data), n), file=sys.stderr)
            sys.exit(1)
        rgb = shot_codec.shot_to_rgb(data[:n], w, h, bpp, args.le)
    else:
        if not args.paths:
            print("port required unless --raw", file=sys.stderr)
            sys.exit(2)
        port = args.paths[0]
        out = args.paths[1] if len(args.paths) > 1 else "shot.png"
        w, h, rgb = capture_serial(port, args.baud, args.timeout, reset=args.reset, le=args.le)

    shot_codec.write_png(out, w, h, rgb)
    print("wrote", out, "(%dx%d)" % (w, h))


if __name__ == "__main__":
    main()
