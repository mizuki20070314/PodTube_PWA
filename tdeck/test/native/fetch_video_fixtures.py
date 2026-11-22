#!/usr/bin/env python3
"""Fetch video frames from the PodTube server into a local folder, for checks made by hand.

Stdlib only. Run as:  python -I test/native/fetch_video_fixtures.py

LOCAL USE ONLY. The frames are third-party video content, so they go to
test/native/fixtures/video-local/, which is git-ignored and must never be
published. The native tests do not read that folder; they use the synthetic
pictures made by make_video_reference.py.

The frames are the 'V' chunk payloads of the same PTAV request the device makes
(src/player/source.cpp: keyless, plain HTTP, the same query). Each payload is one
baseline JPEG as produced by the server's ffmpeg (-c:v mjpeg -pix_fmt yuvj420p).

PODTUBE_BASE_URL and PODTUBE_ACCESS_KEY are read from include/config.h at run
time. The key is only sent in the X-PT-Key header of the play request; it is
never printed and never written to any file.

Outputs (test/native/fixtures/video-local/):
  frame_NNN.jpg   one JPEG per requested frame index
  manifest.json   frame index, pts (ms), byte length, stream header (no key, no sid)
"""
import json
import os
import re
import struct
import sys
import urllib.parse
import urllib.request

VIDEO_ID = "dQw4w9WgXcQ"
FRAMES = [30, 80]          # video frame indices (fps 10 -> pts 3 s and 8 s)
FPS = 10
QUALITY = 8                   # the device default (settings::videoQ)
RATE = 22050                  # the device default sample rate
MAX_STREAM_BYTES = 4 * 1024 * 1024

HERE = os.path.dirname(os.path.abspath(__file__))
TDECK = os.path.normpath(os.path.join(HERE, "..", ".."))
CONFIG_H = os.path.join(TDECK, "include", "config.h")
OUT_DIR = os.path.join(HERE, "fixtures", "video-local")   # git-ignored: third-party frames, never published


def read_define(name):
    pat = re.compile(r'^\s*#define\s+' + name + r'\s+"([^"]*)"')
    with open(CONFIG_H, encoding="utf-8") as f:
        for line in f:
            m = pat.match(line)
            if m:
                return m.group(1)
    raise SystemExit("%s is not defined in include/config.h" % name)


def get_json(url, headers):
    req = urllib.request.Request(url, headers=headers)
    with urllib.request.urlopen(req, timeout=30) as r:
        return json.loads(r.read().decode("utf-8"))


def read_exact(stream, n):
    buf = b""
    while len(buf) < n:
        chunk = stream.read(n - len(buf))
        if not chunk:
            return None
        buf += chunk
    return buf


def read_frames(url, wanted, budget):
    """Parse the PTAV stream until every wanted video frame is seen. Returns (header, frames)."""
    frames = {}
    header = None
    video_index = 0
    got_bytes = 0
    with urllib.request.urlopen(url, timeout=60) as r:
        raw = read_exact(r, 24)
        if raw is None or raw[:4] != b"PTAV":
            raise SystemExit("stream does not start with PTAV")
        _, _, flags, width, height, fps, channels, rate, start_ms, dur_ms = struct.unpack(
            "<4sBBHHBBIII", raw)
        header = {"version": raw[4], "flags": flags, "width": width, "height": height,
                  "fps": fps, "channels": channels, "sampleRate": rate,
                  "startPositionMs": start_ms, "durationMs": dur_ms}
        got_bytes += 24
        while len(frames) < len(wanted) and got_bytes < budget:
            ch = read_exact(r, 12)
            if ch is None:
                break
            got_bytes += 12
            ctype = chr(ch[0])
            pts, length = struct.unpack("<II", ch[4:12])
            payload = read_exact(r, length) if length else b""
            if payload is None:
                break
            got_bytes += length
            if ctype == "X":
                code = json.loads(payload.decode("utf-8", "replace")).get("code", "?")
                raise SystemExit("server error chunk: code=%s" % code)
            if ctype == "E":
                break
            if ctype != "V":
                continue
            if video_index in wanted:
                frames[video_index] = (pts, payload)
            video_index += 1
    return header, frames


def main():
    key = read_define("PODTUBE_ACCESS_KEY")
    base = read_define("PODTUBE_BASE_URL").rstrip("/")
    if not key:
        raise SystemExit("PODTUBE_ACCESS_KEY is empty in include/config.h")

    play_url = base + "/api.cgi/play?" + urllib.parse.urlencode({"v": VIDEO_ID})
    info = get_json(play_url, {"X-PT-Key": key, "X-PT-Hl": "ja", "X-PT-Gl": "JP"})
    sid = info.get("sid", "")
    if not sid:
        raise SystemExit("play response has no sid (title=%r)" % info.get("title", ""))

    # The device forces plain HTTP for media (src/player/source.cpp).
    stream_base = base
    if stream_base.startswith("https://"):
        stream_base = "http://" + stream_base[len("https://"):]
    query = urllib.parse.urlencode({"t": "0.000", "w": 320, "h": 180, "fps": FPS,
                                    "q": QUALITY, "rate": RATE, "video": 1, "audio": 1,
                                    "acodec": "adpcm"})
    av_url = stream_base + "/api.cgi/av/" + sid + "?" + query

    header, frames = read_frames(av_url, set(FRAMES), MAX_STREAM_BYTES)
    missing = [i for i in FRAMES if i not in frames]
    if missing:
        raise SystemExit("frames not received: %s" % missing)

    os.makedirs(OUT_DIR, exist_ok=True)
    manifest = {"video": VIDEO_ID, "stream": header, "query": query, "frames": []}
    for idx in FRAMES:
        pts, payload = frames[idx]
        if payload[:2] != b"\xff\xd8" or payload[-2:] != b"\xff\xd9":
            raise SystemExit("frame %d is not a complete JPEG (SOI/EOI missing)" % idx)
        name = "frame_%03d.jpg" % idx
        with open(os.path.join(OUT_DIR, name), "wb") as f:
            f.write(payload)
        manifest["frames"].append({"file": name, "index": idx, "ptsMs": pts,
                                   "bytes": len(payload)})
        print("saved %s pts=%dms bytes=%d" % (name, pts, len(payload)))
    with open(os.path.join(OUT_DIR, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    print("stream header:", json.dumps(header))


if __name__ == "__main__":
    sys.exit(main())
