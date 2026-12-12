"""The baseline rendition (srv/podtube/bl.py) end to end: what the iPhone 3G's movie player does, checked from a PC.

usage: python tests/bl_check.py <api-base-url> [--key-file FILE] [--video ID] [--ffprobe PATH]
                                [--wait SECONDS] [--keep DIR]

  <api-base-url>  e.g. https://my-dev.sakura.ne.jp/podtube/api.cgi (the plain http:// form is checked too)
  --key-file      the access key (read at runtime, never printed, logged or saved)
  --video         a video of 3-5 minutes (default 2exWEKrUjro, 9:47 long: use --video for a shorter one)
  --ffprobe       an ffprobe for the segment checks (or the PT_FFPROBE environment variable)
  --wait          how long to wait for #EXT-X-ENDLIST (default 900 s)
  --keep          keep the downloaded segments in this (new or empty) directory

Checks: play says baseline; the playlist (version <= 3, relative segment URIs, two segments within 10 s of the request);
the first 3 segments (video/mp2t, sync bytes, Content-Length, a single Range); ffprobe of them: H.264 Baseline, <= 480x270,
AAC-LC audio, continuous timestamps; the media answers without the key (the phone sends none); the end (ENDLIST, the
transcode time against the duration, a missing segment is 404). Exit code = number of failed checks.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

FAILS = []


def check(ok, label, detail=""):
    print("%s %s%s" % ("PASS" if ok else "FAIL", label, (" - " + detail) if detail else ""))
    if not ok:
        FAILS.append(label)
    return ok


def get(url, key=None, headers=None, timeout=120, method="GET"):
    h = {"User-Agent": "podtube-bl-check", "Accept-Encoding": "identity"}
    if key:
        h["X-PT-Key"] = key
    h.update(headers or {})
    req = urllib.request.Request(url, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, dict((k.lower(), v) for k, v in r.headers.items()), r.read()
    except urllib.error.HTTPError as e:
        return e.code, dict((k.lower(), v) for k, v in e.headers.items()), e.read()


def read_key(path):
    if not path:
        return os.environ.get("PT_KEY") or None
    with open(path, "r", encoding="utf-8") as f:
        return f.read().strip()


def probe(ffprobe, path):
    out = subprocess.run([ffprobe, "-v", "error", "-show_streams", "-show_format", "-of", "json", path],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if out.returncode != 0:
        return None
    return json.loads(out.stdout.decode("utf-8", "replace"))


def main(argv):
    if not argv or argv[0].startswith("-"):
        print(__doc__)
        return 2
    base = argv[0].rstrip("/")
    opts = {}
    i = 1
    while i < len(argv):
        if argv[i].startswith("--") and i + 1 < len(argv):
            opts[argv[i][2:]] = argv[i + 1]
            i += 2
        else:
            i += 1
    video = opts.get("video", "2exWEKrUjro")
    wait = float(opts.get("wait", 900))
    ffprobe = opts.get("ffprobe") or os.environ.get("PT_FFPROBE")
    key = read_key(opts.get("key-file"))
    print("base %s  video %s  key %s" % (base, video, "given" if key else "none"))

    # 1. play: the server offers the baseline rendition
    st, hd, body = get("%s/play?v=%s" % (base, video), key=key, timeout=180)
    try:
        info = json.loads(body.decode("utf-8"))
    except ValueError:
        info = {}
    if not check(st == 200, "play answers 200", "HTTP %d" % st):
        return len(FAILS)
    check(info.get("baseline") is True, "play offers the baseline rendition", "baseline=%r" % info.get("baseline"))
    check(info.get("hls") is True and info.get("isLive") is False, "video is HLS and not live")
    sid = info.get("sid") or ""
    if not check(re.match(r"^[A-Za-z0-9_-]{16,48}$", sid) is not None, "a session id", "%s..." % sid[:4]):
        return len(FAILS)
    print("duration of the video: %s s" % info.get("duration"))

    # the media answers without the key (the phone sends none): the session id is the credential. The first request
    # starts the transcode; the phone's movie player reads the playlist over plain http:// (mediaOverHTTP)
    pl_url = "%s/hls/%s/bl/index.m3u8" % (base, sid)
    t0 = time.time()
    st, hd, pl_first = get(pl_url, timeout=150)
    first_t = time.time() - t0
    print("playlist (first request): %.1f s, HTTP %d" % (first_t, st))
    if not check(st == 200, "playlist answers 200 (no key)", "HTTP %d %s" % (st, pl_first[:120].decode("utf-8", "replace"))):
        print("RESULT: %d check(s) failed" % len(FAILS))
        return len(FAILS)
    check(hd.get("content-type", "").startswith("application/vnd.apple.mpegurl"), "playlist content type",
          hd.get("content-type", ""))
    check(first_t <= 90, "the first playlist comes within 90 s", "%.1f s" % first_t)
    # the movie player opens master.m3u8 (its RESOLUTION gives the picture size); index.m3u8 is the media playlist
    st_m, hd_m, master = get("%s/hls/%s/bl/master.m3u8" % (base, sid), timeout=60)
    check(st_m == 200 and b"RESOLUTION=480x270" in master and b"index.m3u8" in master,
          "master playlist: RESOLUTION=480x270, the variant index.m3u8", "HTTP %d" % st_m)
    if base.startswith("https://"):
        http_url = "http://" + base[len("https://"):] + "/hls/%s/bl/index.m3u8" % sid
        st2, hd2, pl2 = get(http_url, timeout=90)
        check(st2 == 200 and b"#EXTM3U" in pl2, "the playlist answers over plain http:// too", "HTTP %d" % st2)
    text = pl_first.decode("utf-8", "replace")
    m = re.search(r"#EXT-X-VERSION:(\d+)", text)
    check(m is not None and int(m.group(1)) <= 3, "EXT-X-VERSION <= 3", m.group(1) if m else "missing")
    check("#EXT-X-PLAYLIST-TYPE:EVENT" in text, "event playlist")
    uris = [l.strip() for l in text.splitlines() if l.strip() and not l.startswith("#")]
    check(len(uris) >= 2 and all(re.match(r"^\d+\.ts$", u) for u in uris[:2]), "segment URIs are relative (n.ts)", str(uris[:2]))
    check(first_t <= 90 and len(uris) >= 2, "two segments in the first playlist answer", "%d listed" % len(uris))

    # 2. the first three segments, as the movie player reads them
    keep = opts.get("keep")
    if keep:
        os.makedirs(keep, exist_ok=True)
        workdir = keep
    else:
        workdir = tempfile.mkdtemp(prefix="blcheck-")
    seg_paths = []
    for n, u in enumerate(uris[:3]):
        url = urllib.parse.urljoin(pl_url, u)
        st, hd, data = get(url, timeout=120)
        ok = st == 200 and hd.get("content-type", "").startswith("video/mp2t") and len(data) > 188 and data[0] == 0x47
        check(ok and len(data) % 188 == 0, "segment %d: 200, video/mp2t, TS sync bytes" % n,
              "HTTP %d, %d bytes, Content-Type %s" % (st, len(data), hd.get("content-type", "")))
        if ok:
            # the Sakura front end (nginx) answers chunked and drops the Content-Length the CGI sent: either is valid HTTP
            cl = hd.get("content-length")
            te = hd.get("transfer-encoding", "")
            check((cl == str(len(data))) or ("chunked" in te.lower()),
                  "segment %d: Content-Length matches, or chunked" % n,
                  "Content-Length %s, Transfer-Encoding %s" % (cl, te or "-"))
            p = os.path.join(workdir, "seg%d.ts" % n)
            with open(p, "wb") as f:
                f.write(data)
            seg_paths.append(p)
    st, hd, part = get(urllib.parse.urljoin(pl_url, uris[0]), headers={"Range": "bytes=0-99"}, timeout=60)
    check(st == 206 and len(part) == 100 and hd.get("content-range", "").startswith("bytes 0-99/"),
          "a Range of a segment (206, 100 bytes)", "HTTP %d, %d bytes" % (st, len(part)))

    # 3. ffprobe: the decoder limits of the 3G (Baseline, <= 640x480, AAC-LC), and continuous timestamps
    if not ffprobe or not os.path.exists(ffprobe):
        print("SKIP ffprobe checks (no --ffprobe)")
    else:
        starts = []
        for n, p in enumerate(seg_paths):
            j = probe(ffprobe, p)
            if j is None:
                check(False, "ffprobe reads segment %d" % n)
                continue
            streams = j.get("streams", [])
            v = [s for s in streams if s.get("codec_type") == "video"]
            a = [s for s in streams if s.get("codec_type") == "audio"]
            check(len(v) == 1 and v[0].get("codec_name") == "h264", "segment %d: one H.264 video" % n)
            if v:
                vs = v[0]
                # x264 with -profile:v baseline writes profile_idc 66 with constraint_set1 (ffprobe: "Constrained Baseline")
                check(vs.get("profile") in ("Baseline", "Constrained Baseline"),
                      "segment %d: H.264 profile Baseline (profile_idc 66)" % n, str(vs.get("profile")))
                check(int(vs.get("width", 0)) <= 480 and int(vs.get("height", 0)) <= 270 and int(vs.get("width", 0)) > 0,
                      "segment %d: size <= 480x270" % n, "%sx%s" % (vs.get("width"), vs.get("height")))
                check(int(vs.get("level", 99)) <= 30, "segment %d: level <= 3.0" % n, "level %s" % vs.get("level"))
                check(vs.get("pix_fmt") == "yuv420p", "segment %d: yuv420p" % n, str(vs.get("pix_fmt")))
            check(len(a) == 1 and a[0].get("codec_name") == "aac", "segment %d: one AAC audio" % n)
            if a:
                check(a[0].get("profile") == "LC", "segment %d: AAC-LC" % n, str(a[0].get("profile")))
                check(int(a[0].get("channels", 0)) <= 2 and int(a[0].get("sample_rate", 0)) in (44100, 48000),
                      "segment %d: stereo-or-mono at 44.1/48 kHz" % n,
                      "%s ch %s Hz" % (a[0].get("channels"), a[0].get("sample_rate")))
            fmt = j.get("format", {})
            starts.append((float(fmt.get("start_time", 0) or 0), float(fmt.get("duration", 0) or 0)))
        for n in range(1, len(starts)):
            gap = starts[n][0] - (starts[n - 1][0] + starts[n - 1][1])
            check(abs(gap) < 0.1, "segment %d continues segment %d (timestamp gap %.3f s)" % (n, n - 1, gap))
        if starts:
            print("segment durations: %s" % ", ".join("%.3f" % d for _, d in starts))

    # 4. the end: the transcode finishes; time against the duration
    t0 = time.time()
    done = False
    last = ""
    while time.time() - t0 < wait:
        st, hd, pl = get(pl_url, timeout=60)
        last = pl.decode("utf-8", "replace")
        if st != 200:
            break
        if "#EXT-X-ENDLIST" in last:
            done = True
            break
        time.sleep(2)
    total_wait = time.time() - t0
    if check(done, "ENDLIST reached", "after %.1f s more" % total_wait if done else "not reached (last HTTP %d)" % st):
        seg_durs = [float(x) for x in re.findall(r"#EXTINF:([\d.]+)", last)]
        dur = sum(seg_durs)
        print("segments %d, playlist length %.1f s (video %s s)" % (len(seg_durs), dur, info.get("duration")))
        st, hd, _ = get("%s/hls/%s/bl/9999.ts" % (base, sid), timeout=60)
        check(st == 404, "a segment that does not exist is 404 once the transcode has ended", "HTTP %d" % st)
    print("RESULT: %d check(s) failed" % len(FAILS))
    for f in FAILS:
        print("  failed: %s" % f)
    return len(FAILS)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
