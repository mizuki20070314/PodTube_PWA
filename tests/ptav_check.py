"""PTAV stream checker.

usage: python tests/ptav_check.py <api base URL> <key> [--video ID] [--t S] [--audio-only] [--fps N] [--seconds N]
"""
import argparse
import gzip
import json
import struct
import sys
import time
import urllib.error
import urllib.request
import warnings
warnings.filterwarnings("ignore", category=DeprecationWarning)
try:
    import audioop
except Exception:
    audioop = None


def call_json(base, key, path):
    url = base.rstrip("/") + path
    req = urllib.request.Request(url)
    if key:
        req.add_header("X-PT-Key", key)
    req.add_header("X-PT-Hl", "ja")
    req.add_header("X-PT-Gl", "JP")
    try:
        r = urllib.request.urlopen(req, timeout=60)
        status, data = r.status, r.read()
    except urllib.error.HTTPError as e:
        status, data = e.code, e.read()
    try:
        obj = json.loads(data.decode("utf-8"))
    except Exception:
        obj = data[:200]
    return status, obj


def open_stream(base, key, path):
    url = base.rstrip("/") + path
    req = urllib.request.Request(url)
    if key:
        req.add_header("X-PT-Key", key)
    req.add_header("X-PT-Hl", "ja")
    req.add_header("X-PT-Gl", "JP")
    return urllib.request.urlopen(req, timeout=60)


def jpeg_info(data):
    i = 0
    n = len(data)
    while i < n - 1:
        if data[i] == 0xFF:
            m = data[i + 1]
            if m == 0xC0:
                if i + 9 < n:
                    precision = data[i + 4]
                    height = (data[i + 5] << 8) | data[i + 6]
                    width = (data[i + 7] << 8) | data[i + 8]
                    return True, precision, width, height
                return False, None, None, None
            if m in (0xD8, 0xD9) or (0xD0 <= m <= 0xD7):
                i += 2
                continue
            if m == 0x00:
                i += 1
                continue
            if i + 3 < n:
                seglen = (data[i + 2] << 8) | data[i + 3]
                if seglen < 2:
                    i += 2
                    continue
                i += 2 + seglen
                continue
            break
        i += 1
    return False, None, None, None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base")
    ap.add_argument("key", nargs="?", default="")
    ap.add_argument("--video", default="dQw4w9WgXcQ")
    ap.add_argument("--t", type=float, default=0.0)
    ap.add_argument("--audio-only", action="store_true")
    ap.add_argument("--fps", type=int, default=10)
    ap.add_argument("--seconds", type=int, default=5)
    ap.add_argument("--acodec", choices=["pcm", "adpcm"], default="pcm")
    args = ap.parse_args()

    base = args.base
    key = args.key
    vid = args.video
    t = args.t
    fps = args.fps
    seconds = args.seconds
    audio_only = args.audio_only
    acodec = args.acodec

    st, play = call_json(base, key, "/play?v=" + vid)
    if st != 200 or not isinstance(play, dict) or not play.get("sid"):
        print("FAIL play: http %s %r" % (st, play))
        return 1
    sid = play["sid"]
    duration = play.get("duration", 0)
    print("play ok: sid=%s duration=%s" % (sid, duration))

    w, h = 320, 180
    rate = 22050
    q = 8
    video_flag = 0 if audio_only else 1
    audio_flag = 1
    params = {
        "t": t, "w": w, "h": h, "fps": fps, "q": q, "rate": rate,
        "video": video_flag, "audio": audio_flag, "acodec": acodec,
    }
    qs = "&".join("%s=%s" % (k, v) for k, v in params.items())
    path = "/av/%s?%s" % (sid, qs)

    t0 = time.time()
    try:
        resp = open_stream(base, key, path)
    except urllib.error.HTTPError as e:
        body = e.read()
        print("FAIL av open: http %s %s" % (e.code, body[:300]))
        return 1
    except Exception as e:
        print("FAIL av open: %r" % e)
        return 1

    buf = bytearray()

    def read_exact(n):
        while len(buf) < n:
            c = resp.read(max(1, n - len(buf)))
            if not c:
                raise EOFError("unexpected EOF")
            buf.extend(c)
        out = bytes(buf[:n])
        del buf[:n]
        return out

    # header 24
    try:
        header = read_exact(24)
    except Exception as e:
        print("FAIL header: %r" % e)
        return 1
    if header[:4] != b"PTAV":
        print("FAIL header magic: %r" % header[:4])
        return 1
    version = header[4]
    flags = header[5]
    width = struct.unpack("<H", header[6:8])[0]
    height = struct.unpack("<H", header[8:10])[0]
    fps_b = header[10]
    channels = header[11]
    rate_b = struct.unpack("<I", header[12:16])[0]
    start_ms = struct.unpack("<I", header[16:20])[0]
    dur_ms = struct.unpack("<I", header[20:24])[0]

    errors = []
    if version != 1:
        errors.append("version %d != 1" % version)
    exp_flags = (1 if video_flag else 0) | (2 if audio_flag else 0)
    if audio_flag and acodec == "adpcm":
        exp_flags |= 0x04
    if flags != exp_flags:
        errors.append("flags %d != %d" % (flags, exp_flags))
    if width != w:
        errors.append("width %d != %d" % (width, w))
    if height != h:
        errors.append("height %d != %d" % (height, h))
    if fps_b != fps:
        errors.append("fps %d != %d" % (fps_b, fps))
    if channels != 1:
        errors.append("channels %d != 1" % channels)
    if rate_b != rate:
        errors.append("rate %d != %d" % (rate_b, rate))
    if abs(start_ms - int(t * 1000)) > 100:
        errors.append("start_ms %d not ~ %d" % (start_ms, int(t * 1000)))

    chunks = []
    first_chunk_elapsed = None
    total_bytes = 24
    media_target = start_ms + seconds * 1000
    max_pts = start_ms
    done = False
    deadline = time.time() + 30
    while not done and time.time() < deadline:
        try:
            ch = read_exact(12)
        except EOFError:
            break
        if first_chunk_elapsed is None:
            first_chunk_elapsed = time.time() - t0
        typ = chr(ch[0])
        pts = struct.unpack("<I", ch[4:8])[0]
        ln = struct.unpack("<I", ch[8:12])[0]
        payload = read_exact(ln) if ln else b""
        total_bytes += 12 + ln
        chunks.append((typ, pts, payload))
        if pts > max_pts:
            max_pts = pts
        if typ in ("E", "X"):
            done = True
            break
        if max_pts >= media_target:
            # collect a bit more then stop
            done = True
            break

    try:
        resp.close()
    except Exception:
        pass
    elapsed = time.time() - t0

    # non-decreasing pts
    pts_list = [c[1] for c in chunks]
    for i in range(len(pts_list) - 1):
        if pts_list[i + 1] < pts_list[i]:
            errors.append("pts decreased at chunk %d" % i)
            break

    v_chunks = [c for c in chunks if c[0] == "V"]
    if acodec == "adpcm":
        a_chunks = [c for c in chunks if c[0] == "P"]
    else:
        a_chunks = [c for c in chunks if c[0] == "A"]
    x_chunks = [c for c in chunks if c[0] == "X"]

    if x_chunks:
        errors.append("X chunk: %s" % x_chunks[0][2][:200])

    # video spacing
    if video_flag and len(v_chunks) >= 2:
        diffs = [v_chunks[i + 1][1] - v_chunks[i][1] for i in range(len(v_chunks) - 1)]
        target = 1000.0 / fps
        for d in diffs:
            if abs(d - target) > max(5, target * 0.1):
                errors.append("video spacing %d ms (want %.1f)" % (d, target))
                break
    # audio length
    block_samples = max(2, (int(rate * 0.1) // 2) * 2)
    if acodec == "adpcm":
        block_bytes = 4 + block_samples // 2
    else:
        block_bytes = block_samples * 2
    if audio_flag and a_chunks:
        if acodec == "adpcm":
            # independent decode per chunk + continuous decode agreement
            cont = b""
            st = (0, 0)
            decoded_chunks = []
            for idx, c in enumerate(a_chunks):
                ln = len(c[2])
                if ln < 4:
                    errors.append("adpcm block %d too short" % idx); break
                pred = struct.unpack("<h", c[2][0:2])[0]
                index = c[2][2]
                payload = c[2][4:]
                # independent decode from embedded state
                pcm_i, _ = audioop.adpcm2lin(payload, 2, (pred, index))
                decoded_chunks.append(pcm_i)
                # continuous decode
                pcm_c, st = audioop.adpcm2lin(payload, 2, st)
                if pcm_i != pcm_c:
                    errors.append("adpcm block %d independent != continuous" % idx); break
                if len(pcm_i) // 2 != block_samples:
                    errors.append("adpcm block %d samples %d != %d" % (idx, len(pcm_i)//2, block_samples)); break
            # pts increments
            for idx in range(1, len(a_chunks)):
                if a_chunks[idx][1] - a_chunks[idx-1][1] < 0:
                    errors.append("audio pts decreased"); break
        else:
            for idx, c in enumerate(a_chunks):
                ln = len(c[2])
                if idx < len(a_chunks) - 1:
                    if ln != block_bytes:
                        errors.append("audio block %d len %d != %d" % (idx, ln, block_bytes))
                        break
                else:
                    if ln <= 0 or ln > block_bytes:
                        errors.append("audio last block len %d" % ln)
                        break
    # first pts approx t
    if chunks:
        first_pts = chunks[0][1]
        if abs(first_pts - int(t * 1000)) > 200:
            errors.append("first pts %d not ~ %d" % (first_pts, int(t * 1000)))
    # A/V coverage agreement within a frame
    if video_flag and audio_flag and v_chunks and a_chunks:
        mv = v_chunks[-1][1]
        ma = a_chunks[-1][1]
        tol = (1000.0 / fps) + 50
        if abs(mv - ma) > tol:
            errors.append("A/V coverage gap %d ms" % (mv - ma))
    # JPEG baseline SOF0 + size
    if video_flag and v_chunks:
        for c in v_chunks[:5]:
            ok, prec, wj, hj = jpeg_info(c[2])
            if not ok:
                errors.append("JPEG not baseline SOF0")
                break
            if (wj, hj) != (w, h):
                errors.append("JPEG size %dx%d != %dx%d" % (wj, hj, w, h))
                break
            if prec != 8:
                errors.append("JPEG precision %d" % prec)
                break

    # print report
    print("header: magic=PTAV version=%d flags=%d size=%dx%d fps=%d rate=%d start=%dms dur=%dms" % (
        version, flags, width, height, fps_b, rate_b, start_ms, dur_ms))
    print("chunks: total=%d V=%d A=%d E=%d X=%d" % (
        len(chunks), len(v_chunks), len(a_chunks),
        sum(1 for c in chunks if c[0] == "E"), len(x_chunks)))
    if v_chunks:
        print("first V pts=%d last V pts=%d" % (v_chunks[0][1], v_chunks[-1][1]))
    if a_chunks:
        print("first A pts=%d last A pts=%d block=%d bytes" % (a_chunks[0][1], a_chunks[-1][1], len(a_chunks[0][2])))
    print("time to first chunk: %.0f ms" % (first_chunk_elapsed * 1000 if first_chunk_elapsed is not None else -1))
    print("elapsed: %.2f s, bytes: %d, KB/s: %.1f" % (elapsed, total_bytes, total_bytes / 1024.0 / max(elapsed, 1e-9)))
    if errors:
        print("FAILURES:")
        for e in errors:
            print("  - " + e)
        return 1
    print("ALL CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
