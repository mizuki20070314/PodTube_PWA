#!/usr/bin/env python3
"""Writes the synthetic test pictures of the native video decode test, with their reference decodes.

  smooth_320x180.jpg    a generated smooth 4:2:0 picture (deterministic; PIL encodes it)
  texture_320x180.jpg   a generated 4:2:0 picture with photo-like texture: a seeded grain, hard-edged
                        shapes and a chroma checkerboard (deterministic; PIL encodes it)
  *.ref.ppm             the reference decode of each of them (binary P6)
  manifest.json         the pictures above, and selftest_320x180.jpg (made by make_jpeg_selftest.py)

Every picture is computed from formulas: no video, no server and no third-party image is used. The
reference of each JPEG is Pillow's decode (libjpeg-turbo, default settings). The native test
(test/native/video_decode_test.cpp) compares the firmware's JPEGDEC output with these files.

    python -I test/native/make_video_reference.py

Pillow lives in the user site-packages, which -I skips, so it is appended here.
"""
import json
import math
import os
import site
import sys

sys.path.append(site.getusersitepackages())
from PIL import Image, JpegImagePlugin  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "fixtures", "video")
W, H = 320, 180
SMOOTH_QUALITY = 90
TEXTURE_QUALITY = 65          # about 10 KB, the size of the frames the server sends at 30 fps, q = 10
TEXTURE_SEED = 20261122


class Lcg:
    """A 31-bit linear congruential generator: the same sequence on every Python version."""

    def __init__(self, seed):
        self.state = seed & 0x7FFFFFFF

    def next_bits(self):
        self.state = (self.state * 1103515245 + 12345) & 0x7FFFFFFF
        return self.state >> 16


def clamp8(v):
    return max(0, min(255, int(round(v))))


def make_smooth():
    im = Image.new("RGB", (W, H))
    px = im.load()
    for y in range(H):
        for x in range(W):
            px[x, y] = (round(255 * x / (W - 1)),
                        round(255 * y / (H - 1)),
                        round(128 + 127 * math.sin((x + y) / 23.0)))
    path = os.path.join(OUT, "smooth_320x180.jpg")
    im.save(path, format="JPEG", quality=SMOOTH_QUALITY, subsampling=2, optimize=False, progressive=False)
    return path


def make_texture():
    rng = Lcg(TEXTURE_SEED)
    im = Image.new("RGB", (W, H))
    px = im.load()
    discs = ((70, 60, 34, (220, 60, 40)), (200, 110, 48, (40, 90, 230)), (265, 40, 22, (240, 220, 60)))
    for y in range(H):
        for x in range(W):
            r = 128 + 100 * math.sin(x / 37.0)
            g = 128 + 100 * math.cos(y / 29.0)
            b = 128 + 90 * math.sin((x + y) / 53.0)
            if 150 <= x < 230 and 20 <= y < 80:                 # a hard-edged rectangle
                r, g, b = 30, 200, 90
            for cx, cy, rad, (dr, dg, db) in discs:             # hard-edged discs
                if (x - cx) ** 2 + (y - cy) ** 2 <= rad * rad:
                    r, g, b = dr, dg, db
            if y >= 140 and (x // 2 + y // 2) % 2 == 0:          # a chroma checkerboard band
                r, g, b = 250 - 0.3 * r, 40 + 0.4 * g, 120
            grain = rng.next_bits() % 21 - 10                   # film-like grain, -10 .. +10
            px[x, y] = (clamp8(r + grain), clamp8(g + grain), clamp8(b + grain))
    path = os.path.join(OUT, "texture_320x180.jpg")
    im.save(path, format="JPEG", quality=TEXTURE_QUALITY, subsampling=2, optimize=False, progressive=False)
    return path


def check_jpeg(path):
    name = os.path.basename(path)
    im = Image.open(path)
    if im.format != "JPEG" or im.size != (W, H):
        raise SystemExit("%s: expected a %dx%d JPEG, got %s %s" % (name, W, H, im.format, im.size))
    if JpegImagePlugin.get_sampling(im) != 2:
        raise SystemExit("%s: expected 4:2:0 subsampling" % name)
    if im.info.get("progressive") or im.info.get("progression"):
        raise SystemExit("%s: expected a baseline JPEG" % name)


def write_reference(jpg_path):
    dst = jpg_path[:-len(".jpg")] + ".ref.ppm"
    Image.open(jpg_path).convert("RGB").save(dst, format="PPM")
    print("wrote", os.path.basename(dst), os.path.getsize(dst), "bytes")
    return dst


def picture_entry(name, generator, quality, reference):
    path = os.path.join(OUT, name)
    entry = {"file": name, "width": W, "height": H, "subsampling": "4:2:0", "baseline": True,
             "bytes": os.path.getsize(path), "generator": generator}
    if quality is not None:
        entry["quality"] = quality
    entry["reference"] = reference
    return entry


def main():
    pictures = []
    for make, quality in ((make_smooth, SMOOTH_QUALITY), (make_texture, TEXTURE_QUALITY)):
        jpg = make()
        check_jpeg(jpg)
        ref = write_reference(jpg)
        pictures.append(picture_entry(os.path.basename(jpg), "make_video_reference.py", quality,
                                      os.path.basename(ref)))
    selftest = os.path.join(OUT, "selftest_320x180.jpg")
    if os.path.exists(selftest):
        check_jpeg(selftest)
        pictures.append(picture_entry("selftest_320x180.jpg", "make_jpeg_selftest.py", 90,
                                      "src/player/jpeg_selftest_data.h (scalar decode, every 4th pixel)"))
    manifest = {
        "note": "Synthetic test pictures only. Each one is computed from a formula by the generator named "
                "here. No video, server or third-party image content.",
        "pictures": pictures,
    }
    with open(os.path.join(OUT, "manifest.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    print("wrote manifest.json with", len(pictures), "pictures")


if __name__ == "__main__":
    sys.exit(main())
