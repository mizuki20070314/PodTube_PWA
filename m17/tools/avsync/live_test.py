#!/usr/bin/env python3
"""Live playback on the device's ffmpeg line, measured locally (no device; no live stream needed).

A synthetic live source serves a sliding window of HLS the way a broadcast does: a video playlist (MPEG-TS segments) and an audio
playlist (ADTS segments with ID3 transport time stamps, as YouTube's), 15 segments in the window.  The live edge moves on in real
time, one segment each time the real duration of the last one has passed.  The segments are real segments of a VOD (fetched once
through the dev server's relay and cached outside the repository), so the time stamps are the real ones.  The live edge of the
audio playlist can be moved against the video one (--lead): that is the race between two playlists that are fetched a moment apart.

The lines under test are the app's: player/hls.lua live_master (the local master) and the player/ffargs.lua live argv, run through
lupa.  The comparison "two inputs" builds the other design (one input per track, each with -live_start_index).

  python tools/avsync/live_test.py                     all runs (about 3 minutes)
  python tools/avsync/live_test.py --only lead0 --seconds 30
  python tools/avsync/live_test.py --only lead0 --unpaced   the decoder's headroom here (not the device's)

The dev server must be running for the first run (python tests/devserver.py 8080): it caches the source segments once.
The local ffmpeg is 6.1; the device has 4.0.  n4.0 hls.c was read for the options used (live_start_index, the alignment of
playlists in one demuxer, ID3 time stamps); see the report.
"""
import argparse, errno, json, os, re, subprocess, tempfile, threading, time, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urljoin

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.normpath(os.path.join(HERE, "..", "..", "app"))
FFMPEG = "/usr/local/bin/ffmpeg"  # the local ffmpeg (6.1); the device's /usr/bin/ffmpeg is the one ffargs.lua names
SRC_DIR = os.path.join(tempfile.gettempdir(), "pt_live_src")      # cached source segments (outside the repository)
SRC_VIDEO = "dQw4w9WgXcQ"
WINDOW = 15                       # segments in a playlist
START_EDGE = 14                   # the live edge at the start: the first window is segments 0..14
W, H = 640, 360
FRAME = W * H * 3 // 2
FPS = 30                          # the picture rate of the run (the app's fps= filter)
RATE = 44100
BYTES_PER_S = {"v": FPS * FRAME, "a": RATE * 4}     # what the device takes per second (sound: 2 channels of 16 bit)
PREFILL = {"v": 8 * FRAME, "a": RATE * 4 // 5}      # what it holds before it stops reading (the picture sets, the sound ring)
UNPACED = False                   # --unpaced: read the pipes as fast as ffmpeg writes (decoder headroom, not the device)


def get(url, timeout=60):
    with urllib.request.urlopen(url, timeout=timeout) as r:
        return r.read()


def parse_media(text):
    """(duration, uri) of every segment of a media playlist"""
    out, dur = [], None
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("#EXTINF:"):
            dur = float(line[8:].split(",")[0])
        elif line and not line.startswith("#"):
            out.append((dur, line))
    return out


def prepare_source(server, need):
    """the first `need` segments of the 360p picture and its sound of a VOD, cached in SRC_DIR; returns the durations"""
    meta_path = os.path.join(SRC_DIR, "meta.json")
    if os.path.exists(meta_path):
        meta = json.load(open(meta_path))
        if meta["need"] >= need and all(os.path.exists(os.path.join(SRC_DIR, f)) for f in meta["files"]):
            return meta["durations"]
    api = server.rstrip("/") + "/api.cgi/"
    sid = json.loads(get(api + "play?v=" + SRC_VIDEO))["sid"]
    master = get(api + "hls/%s/master.m3u8?maxh=360&hl=en" % sid).decode("utf-8")
    lines = master.splitlines()
    picture = group = None
    for i, line in enumerate(lines):
        if line.startswith("#EXT-X-STREAM-INF:") and ("RESOLUTION=%dx%d" % (W, H)) in line:
            group = re.search(r'AUDIO="([^"]+)"', line).group(1)
            picture = lines[i + 1].strip()
            break
    if not picture:
        raise SystemExit("the VOD has no %dx%d picture" % (W, H))
    sound = None
    for line in lines:
        if line.startswith("#EXT-X-MEDIA:") and ('GROUP-ID="%s"' % group) in line:
            sound = re.search(r'URI="([^"]+)"', line).group(1)
            break
    vsegs = parse_media(get(urljoin(server, picture)).decode("utf-8"))
    asegs = parse_media(get(urljoin(server, sound)).decode("utf-8"))
    os.makedirs(SRC_DIR, exist_ok=True)
    files, durs = [], []
    for i in range(need):
        vn, an = "v_%03d.ts" % i, "a_%03d.aac" % i
        with open(os.path.join(SRC_DIR, vn), "wb") as f:
            f.write(get(urljoin(server, vsegs[i][1])))
        with open(os.path.join(SRC_DIR, an), "wb") as f:
            f.write(get(urljoin(server, asegs[i][1])))
        files += [vn, an]
        durs.append(vsegs[i][0])
    json.dump({"need": need, "files": files, "durations": durs}, open(meta_path, "w"))
    return durs


class Source:
    """the live source: which segments are on the air now, and the playlists of the two renditions"""

    def __init__(self, durations, lead=0, end=False):
        self.durations, self.lead, self.end = durations, lead, end
        self.total = len(durations)
        self.cum = [0.0]                      # cum[i] = where segment i starts in the content
        for d in durations:
            self.cum.append(self.cum[-1] + d)
        self.t0 = time.time()
        self.stats = {"reloads": 0, "segments": 0, "missing": 0}    # what the app's ffmpeg asked the source for

    def edge_at(self, t):
        """the newest complete segment t seconds after the start: segment START_EDGE is complete at t = 0, and each further one
        is complete when its own (real) duration has been broadcast"""
        e = START_EDGE
        while e + 1 < self.total and self.cum[e + 2] - self.cum[START_EDGE + 1] <= t:
            e += 1
        return e

    def window(self, kind):
        lead = self.lead if kind == "a" else 0
        edge = min(max(0, self.edge_at(time.time() - self.t0) + lead), self.total - 1)
        return max(0, edge - WINDOW + 1), edge

    def playlist(self, kind):
        first, last = self.window(kind)
        out = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:6", "#EXT-X-MEDIA-SEQUENCE:%d" % first]
        for i in range(first, last + 1):
            out.append("#EXTINF:%.3f," % self.durations[i])
            out.append("%s/%d.%s" % (kind, i, "ts" if kind == "v" else "aac"))
        if self.end and last >= self.total - 1:
            out.append("#EXT-X-ENDLIST")
        return "\n".join(out) + "\n"

    def segment(self, kind, n):
        first, last = self.window(kind)
        if n < first or n > last:
            return None                      # it has left the window (or is not on the air yet)
        return os.path.join(SRC_DIR, ("v_%03d.ts" if kind == "v" else "a_%03d.aac") % n)


def serve(source):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def log_message(self, *args):
            pass

        def do_GET(self):
            path = self.path.split("?")[0]
            m = re.match(r"^/([va])/(\d+)\.(ts|aac)$", path)
            if path in ("/v.m3u8", "/a.m3u8"):
                source.stats["reloads"] += path == "/v.m3u8"
                body = source.playlist(path[1]).encode("utf-8")
                ctype = "application/vnd.apple.mpegurl"
            else:
                seg = source.segment(m.group(1), int(m.group(2))) if m else None
                if not seg:
                    source.stats["missing"] += 1
                    self.send_response(404)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                source.stats["segments"] += 1
                with open(seg, "rb") as f:
                    body = f.read()
                ctype = "video/mp2t" if m.group(1) == "v" else "audio/aac"
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def app_argv(lua, master_path, video_url, audio_url):
    """the app's live argv (probe on: showinfo / ashowinfo, for the first time stamps) for the local master of the app"""
    ffargs = lua.eval('require("player.ffargs")')
    hls = lua.eval('require("player.hls")')
    with open(master_path, "w") as f:
        f.write(hls.live_master(video_url, audio_url, 962461))
    spec = lua.table_from(dict(live=True, master=master_path, fps=30, fps_arg="30", w=W, h=H, speed=1, rate=44100, threads=3,
                               probe=True))
    t = ffargs.build(spec)
    argv = [t[i] for i in range(1, len(t) + 1)]
    argv[0] = FFMPEG
    argv[argv.index("-loglevel") + 1] = "info"
    # ffmpeg 6.1 refuses http inside a LOCAL master unless it is whitelisted.  The device's 4.0 has no such option and no such
    # check (hls.c of n4.0 has no protocol whitelist), so the app's argv does not carry it: this is for the local run only.
    i = argv.index("-i")
    argv[i:i] = ["-protocol_whitelist", "file,http,https,tcp,tls"]
    return argv


def two_input_argv(video_url, audio_url):
    """the other design, for comparison: one input per track, each started at its own live edge.  -copyts keeps the time stamps of
    each track as they are: without it ffmpeg moves every input to start at 0, and a 5 s difference in where the two playlists
    start would not show at all"""
    return [FFMPEG, "-hide_banner", "-loglevel", "info", "-nostdin", "-nostats",
            "-copyts", "-seek_timestamp", "1", "-live_start_index", "-3", "-thread_queue_size", "64", "-c:v", "h264", "-threads", "3",
            "-i", video_url,
            "-copyts", "-seek_timestamp", "1", "-live_start_index", "-3", "-thread_queue_size", "64", "-i", audio_url,
            "-map", "0:v:0", "-an", "-sn", "-pix_fmt", "yuv420p", "-vf", "showinfo", "-f", "rawvideo", "pipe:3",
            "-map", "1:a:0", "-vn", "-sn", "-ac", "2", "-ar", "44100", "-af", "ashowinfo", "-f", "s16le", "pipe:4"]


def first_by_instance(text, tag):
    """pts_time of the first line of each filter instance (Parsed_<tag>_<n>), by n: the lowest n is the first filter of its chain"""
    out = {}
    for n, pts in re.findall(r"Parsed_%s_(\d+) @ [^\]]+\] n:\s*\d+ pts:\s*-?\d+ pts_time:(-?[\d.]+)" % tag, text):
        out.setdefault(int(n), float(pts))
    return out


def run(name, argv, seconds, two, lead, end, src):
    log_path = os.path.join(tempfile.gettempdir(), "pt_live_test_%s.log" % name)
    vr, vw = os.pipe()
    ar, aw = os.pipe()
    fv, fa = os.dup(vw), os.dup(aw)          # the child puts the write ends on descriptors 3 (picture) and 4 (sound)

    def child():
        os.dup2(fv, 3)
        os.dup2(fa, 4)

    stats = {"v_times": [], "v_bytes": 0, "a_bytes": 0, "a_log": [], "a_first": None, "v_eof": None, "a_eof": None}

    def pace(kind):
        """the device takes the picture at FPS and the sound at 44.1 kHz in real time and stops reading when its buffer is full:
        a pipe is read no faster than that (plus the buffer), so ffmpeg runs only as fast as the live edge lets it"""
        if UNPACED:
            return
        while True:
            have = stats["v_bytes"] if kind == "v" else stats["a_bytes"]
            if have <= (time.time() - t_spawn) * BYTES_PER_S[kind] + PREFILL[kind]:
                return
            time.sleep(0.005)

    def reader(fd, kind):
        while True:
            pace(kind)
            try:
                b = os.read(fd, 65536)
            except OSError as e:
                if e.errno == errno.EINTR:
                    continue
                break
            if not b:
                stats[kind + "_eof"] = time.time()
                break
            now = time.time()
            if kind == "a":
                if stats["a_first"] is None:
                    stats["a_first"] = now
                stats["a_bytes"] += len(b)
                stats["a_log"].append((now, stats["a_bytes"]))
            else:
                before = stats["v_bytes"] // FRAME
                stats["v_bytes"] += len(b)
                stats["v_times"].extend([now] * (stats["v_bytes"] // FRAME - before))

    with open(log_path, "w") as logf:
        t_spawn = time.time()
        # os.pipe / os.dup descriptors are not inheritable, so only the two dup2 results reach ffmpeg
        proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=logf,
                                preexec_fn=child, close_fds=False)
    for fd in (vw, aw, fv, fa):
        os.close(fd)
    tv = threading.Thread(target=reader, args=(vr, "v"), daemon=True)
    ta = threading.Thread(target=reader, args=(ar, "a"), daemon=True)
    tv.start()
    ta.start()
    deadline = t_spawn + seconds
    while time.time() < deadline and proc.poll() is None:
        time.sleep(0.2)
    rc = proc.poll()
    running = rc is None
    if running:
        proc.kill()
        rc = proc.wait()
    tv.join(3)
    ta.join(3)
    os.close(vr)
    os.close(ar)

    times = stats["v_times"]
    first_v = times[0] if times else None
    span = (times[-1] - first_v) if len(times) > 1 else 0.0
    fps = (len(times) - 1) / span if span > 0 else 0.0
    # from the 10th second on, the start burst (the pre-buffered segments are read at once) is over
    steady = [t for t in times if first_v and t >= first_v + 10.0]
    sfps = (len(steady) - 1) / (steady[-1] - steady[0]) if len(steady) > 1 and steady[-1] > steady[0] else 0.0
    after = [(t, b) for t, b in stats["a_log"] if first_v and t >= first_v + 10.0]
    srate = ((after[-1][1] - after[0][1]) / 4 / 44100.0 / (after[-1][0] - after[0][0])
             if len(after) > 1 and after[-1][0] > after[0][0] else 0.0)
    gaps = [b - a for a, b in zip(times, times[1:])]
    gap_max = max(gaps) if gaps else 0.0
    per5 = []
    if first_v:
        for k in range(int(seconds // 5)):
            lo = first_v + 5 * k
            per5.append(sum(1 for t in times if lo <= t < lo + 5))
    text = open(log_path, encoding="utf-8", errors="replace").read()
    vi, ai = first_by_instance(text, "showinfo"), first_by_instance(text, "ashowinfo")
    sound_s = stats["a_bytes"] / 4 / 44100.0
    sound_span = (time.time() - stats["a_first"]) if stats["a_first"] else 0.0
    kind = "two inputs" if two else "one input"
    print("== %s: %s, the audio playlist %+d segment(s) against the picture%s; pipes read %s" % (
        name, kind, lead, ", ENDLIST in the source" if end else "", "as fast as ffmpeg writes" if UNPACED else "at real time"))
    print("   start: first picture %s after spawn, first sound %s" % (
        "%.2f s" % (first_v - t_spawn) if first_v else "never", "%.2f s" % (stats["a_first"] - t_spawn) if stats["a_first"] else "never"))
    print("   picture: %d frames, %.1f fps over %.1f s (from second 10 on %.1f fps); longest gap %.0f ms; per 5 s from the first picture: %s"
          % (len(times), fps, span, sfps, gap_max * 1000, per5))
    print("   source: %d reloads of the picture playlist, %d segments read, %d requests for segments that had left the window" % (
        src.stats["reloads"], src.stats["segments"], src.stats["missing"]))
    print("   sound: %.1f s of PCM in %.1f s (%.2fx real time); from second 10 on %.2fx real time" % (
        sound_s, sound_span, sound_s / sound_span if sound_span else 0, srate))
    if vi and ai:
        raw_v, raw_a = vi[min(vi)], ai[min(ai)]
        out_v, out_a = vi[max(vi)], ai[max(ai)]
        print("   first time stamps before fps / aresample (the source's own): picture %.3f s, sound %.3f s -> sound minus picture %+.0f ms"
              % (raw_v, raw_a, (raw_a - raw_v) * 1000))
        print("   first time stamps after them (what the pipes carry): picture %.3f s, sound %.3f s" % (out_v, out_a))
    else:
        print("   first time stamps: not reported (picture filters %d, sound filters %d)" % (len(vi), len(ai)))
    if end:
        print("   end: ffmpeg %s, picture EOF %s, sound EOF %s" % (
            "exited by itself with code %s" % rc if not running else "still running at the deadline (stopped)",
            "yes" if stats["v_eof"] else "no", "yes" if stats["a_eof"] else "no"))
    else:
        print("   at the end of the run ffmpeg was %s" % ("still running (stopped now)" if running else "gone (exit code %s)" % rc))
    issues = [l for l in text.splitlines() if re.search(r"error|failed|Failed|Error|403|404|410", l)]
    for l in issues[:3]:
        print("   log: " + l[:150])
    return {"fps": sfps, "first_v": first_v, "t_spawn": t_spawn,
            "diff_ms": (ai[min(ai)] - vi[min(vi)]) * 1000 if vi and ai else None}


CASES = [
    # name, lead of the audio playlist (segments), two inputs?, source ends (ENDLIST)?, seconds of the run
    ("lead0", 0, False, False, None),
    ("lead+1", 1, False, False, None),
    ("lead-1", -1, False, False, None),
    ("two-lead+1", 1, True, False, 25.0),
    ("end", 0, False, True, 35.0),
]


def main():
    global UNPACED
    ap = argparse.ArgumentParser()
    ap.add_argument("--server", default="http://localhost:8080/podtube/")
    ap.add_argument("--seconds", type=float, default=40.0)
    ap.add_argument("--only", choices=[c[0] for c in CASES])
    ap.add_argument("--unpaced", action="store_true", help="read the pipes as fast as ffmpeg writes (decoder headroom)")
    args = ap.parse_args()
    UNPACED = args.unpaced
    from lupa.luajit21 import LuaRuntime
    lua = LuaRuntime(unpack_returned_tuples=True)
    lua.execute('package.path = "%s/?.lua;" .. package.path' % APP.replace("\\", "/"))
    need = 30
    durs = prepare_source(args.server, need)
    print("source: %d segments (%.0f s) of the 360p picture and sound of a VOD, in %s" % (need, sum(durs), SRC_DIR))
    for name, lead, two, end, secs in CASES:
        if args.only and args.only != name:
            continue
        seconds = secs or args.seconds
        total = 18 if end else need
        src = Source(durs[:total], lead=lead, end=end)
        server = serve(src)
        base = "http://127.0.0.1:%d" % server.server_address[1]
        master = os.path.join(tempfile.gettempdir(), "pt_live_test_%s.m3u8" % name)
        argv = two_input_argv(base + "/v.m3u8", base + "/a.m3u8") if two else app_argv(lua, master, base + "/v.m3u8", base + "/a.m3u8")
        run(name, argv, seconds, two, lead, end, src)
        server.shutdown()
        server.server_close()


if __name__ == "__main__":
    main()
