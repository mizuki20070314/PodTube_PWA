"""Baseline H.264 for the iPhone 3G.

The 3G's hardware decoder takes H.264 Baseline only (<= 640x480, <= 1.5 Mbps) with AAC-LC audio, and YouTube serves
only Main and High profile H.264 (measured on 4 videos, 2026-12-12: itag 18 is Main 3.0, HLS and DASH too). So for a
video the server resolved, ffmpeg reads the upstream H.264 variant (at most 360p) and the AAC-LC audio rendition from
googlevideo and writes a Baseline HLS into cache/bl/<sid>/: MPEG-TS segments of 6 s, an event playlist.

Served (PATH_INFO under hls/<sid>/bl/):
  index.m3u8   the playlist as it is written; it grows, and gets #EXT-X-ENDLIST when the transcode has finished
  <n>.ts       one segment (a single Range is supported)

Rules:
- The transcode starts with the first playlist request of a session and runs once per session (ffmpeg, under nice).
- At most MAX_RUNNING transcodes run at a time; a request that would start another one answers 503.
- A transcode stops when no request for its files arrived for IDLE_STOP seconds, or when its output passes CAP_BYTES.
  Every bl request first checks all transcodes (sweep). A transcode that stopped (idle) or failed (killed) is started
  again by the next request for its playlist, master or segments, from the first segment that was never made (restart;
  at most RUNS_MAX runs per session, after that 410). A capped one answers 410 for the segments never made.
- cache/bl/<sid> is deleted with the session (hls.purge calls purge()).
- Live streams and videos without an H.264 variant are not transcoded.

On the server (FreeBSD) the transcode is `/bin/sh -c 'nice -n 10 ffmpeg ...'` in its own process group, so that one
killpg stops both; the shell's `times` output at the end of ffmpeg.log is the CPU time. The Windows branch (the dev
server only) starts ffmpeg directly and uses taskkill / tasklist.
"""
import json
import os
import re
import shlex
import shutil
import signal
import subprocess
import time
import urllib.parse

try:
    import fcntl
except ImportError:                  # Windows: the dev server only
    fcntl = None

from . import config, hls
from .util import HttpError

IDLE_STOP = 90                       # seconds without a request for the session's files: the transcode stops
CAP_BYTES = 300 * 1024 * 1024        # output of one session
MAX_RUNNING = 2
RUNS_MAX = 8                         # runs of one session (the first, then a restart each); after that 410
PLAYLIST_WAIT = 10.0                 # the playlist answers at two segments (or when the transcode has ended)
SEGMENT_WAIT = 15.0                  # a segment ahead of the encoder is waited for this long
SEG_SECONDS = 6
MAX_SRC_HEIGHT = 360                 # the upstream H.264 variant that is read
OUT_W, OUT_H = 480, 270              # the 3G shows 480x270 (16:9) inside its 640x480 limit
MAX_FPS = 30
NICE = 10
RW_TIMEOUT = "20000000"              # microseconds, for each read from googlevideo

REASONS = {200: "OK", 206: "Partial Content", 404: "Not Found", 410: "Gone", 416: "Range Not Satisfiable",
           501: "Not Implemented", 502: "Bad Gateway", 503: "Service Unavailable"}


class Busy(Exception):
    """MAX_RUNNING transcodes are running."""


class Unavailable(Exception):
    """No transcode for this video: no encoder, no H.264 variant, no HLS."""

    def __init__(self, message):
        Exception.__init__(self, message)
        self.message = message


# ---------------------------------------------------------------------------------------------------------------------
# what the server can do
# ---------------------------------------------------------------------------------------------------------------------

def _exe(name):
    p = os.path.expanduser(str(config.get(name) or ""))
    if p and os.path.isfile(p) and os.access(p, os.X_OK):
        return p
    return None


def ffmpeg_path():
    """The encoder (config `ffmpeg_path`: a build with libx264; the Immich one on the Sakura host). None when it is not
    an executable file. It reads its input from a pipe (the fetch process below), so it needs no TLS."""
    return _exe("ffmpeg_path")


def fetch_path():
    """The fetch process (config `ffmpeg_fetch_path`: a build with TLS, the 6.1.1 one on the Sakura host). It reads the
    upstream HLS over https and copies it into one MPEG-TS on stdout. The Immich build has no TLS at all."""
    return _exe("ffmpeg_fetch_path")


def offered(info):
    """The `play` answer offers the baseline rendition: an HLS video that is not live, and both encoders."""
    return (bool(info.get("hlsURL")) and not info.get("isLive") and not info.get("isLiveNow")
            and ffmpeg_path() is not None and fetch_path() is not None)


# ---------------------------------------------------------------------------------------------------------------------
# files and processes (each transcode lives in cache/bl/<sid>/)
#   state     running | done | stopped | capped | failed
#   pid       the process group leader (the shell on the server, ffmpeg on Windows)
#   touch     its mtime is the time of the last request for the session's bl files
#   index.m3u8, <n>.ts, ffmpeg.log
# ---------------------------------------------------------------------------------------------------------------------

def root():
    return os.path.join(config.CACHE, "bl")


def _dir(sid):
    return os.path.join(root(), sid)


def _read(path):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return f.read()
    except (OSError, ValueError):
        return None


def _write(path, text):
    tmp = "%s.%d.tmp" % (path, os.getpid())
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    os.replace(tmp, path)


def _state(sdir):
    return (_read(os.path.join(sdir, "state")) or "").strip()


def _pid(sdir):
    try:
        return int((_read(os.path.join(sdir, "pid")) or "").strip())
    except ValueError:
        return 0


def _runs(sdir):
    """The playlist files of the session's runs, in order: the first run writes index.m3u8, a restart writes runN.m3u8
    (the file `runs` lists them)."""
    names = (_read(os.path.join(sdir, "runs")) or "").split()
    return names or ["index.m3u8"]


def _entries(text):
    """(seconds, name) of each segment of a playlist, in order."""
    out = []
    dur = None
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("#EXTINF:"):
            try:
                dur = float(line[len("#EXTINF:"):].split(",")[0])
            except ValueError:
                dur = 0.0
        elif line and not line.startswith("#") and dur is not None:
            out.append((dur, line))
            dur = None
    return out


def _playlist(sdir):
    """The playlist as the phone reads it: the segments of every run, in order (a restarted run continues the numbering
    and the timeline of the one before it), and #EXT-X-ENDLIST once the last run has finished."""
    names = _runs(sdir)
    if len(names) == 1:
        return _read(os.path.join(sdir, names[0])) or ""
    target = 1
    body = []
    ended = False
    for n in names:
        text = _read(os.path.join(sdir, n)) or ""
        m = re.search(r"#EXT-X-TARGETDURATION:(\d+)", text)
        if m:
            target = max(target, int(m.group(1)))
        body.extend("#EXTINF:%.6f,\n%s\n" % (d, name) for d, name in _entries(text))
        ended = "#EXT-X-ENDLIST" in text
    return ("#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:%d\n#EXT-X-MEDIA-SEQUENCE:0\n"
            "#EXT-X-PLAYLIST-TYPE:EVENT\n" % target) + "".join(body) + ("#EXT-X-ENDLIST\n" if ended else "")


def _touch(sdir):
    p = os.path.join(sdir, "touch")
    try:
        with open(p, "a"):
            pass
        os.utime(p, None)
    except OSError:
        pass


def _touched(sdir):
    try:
        return os.path.getmtime(os.path.join(sdir, "touch"))
    except OSError:
        return 0


def _size(sdir):
    total = 0
    try:
        for n in os.listdir(sdir):
            if n.endswith(".ts"):
                total += os.path.getsize(os.path.join(sdir, n))
    except OSError:
        pass
    return total


_CHILDREN = {}      # the transcodes this process started: poll() reaps them (a finished child is a zombie until then)


def _alive(pid):
    if pid <= 0:
        return False
    child = _CHILDREN.get(pid)
    if child is not None:
        if child.poll() is None:
            return True
        _CHILDREN.pop(pid, None)
        return False
    if os.name == "nt":
        try:
            out = subprocess.check_output(["tasklist", "/FI", "PID eq %d" % pid, "/NH"], stderr=subprocess.DEVNULL)
        except (OSError, subprocess.CalledProcessError):
            return False
        return re.search(br"\s%d\s" % pid, out) is not None
    try:
        os.kill(pid, 0)
    except PermissionError:
        return True
    except OSError:
        return False
    return True


def _kill(pid, force=False):
    if pid <= 0:
        return
    try:
        if os.name == "nt":
            subprocess.call(["taskkill", "/PID", str(pid), "/T", "/F"], stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
        else:
            os.killpg(pid, signal.SIGKILL if force else signal.SIGTERM)
    except OSError:
        pass


def _reconcile(sdir):
    """The state of a transcode, from its state file, its process and its playlist (a dead process without ENDLIST
    has failed)."""
    st = _state(sdir)
    if st == "":
        return "failed"
    if st != "running":
        return st
    if _alive(_pid(sdir)):
        return "running"
    st = "done" if "#EXT-X-ENDLIST" in _playlist(sdir) else "failed"
    _write(os.path.join(sdir, "state"), st)
    # the shell wrapper prints "bl: pipeline exit N" last (137 = killed): kept in the log for the next time
    m = re.findall(r"bl: pipeline exit (\d+)", _read(os.path.join(sdir, "ffmpeg.log")) or "")
    config.log("bl %s %s exit %s" % (st, os.path.basename(sdir)[:4], m[-1] if m else "?"))
    return st


def _stop(sdir, state):
    """Ends a transcode: SIGTERM to its process group (ffmpeg then closes its playlist), SIGKILL after 3 s. On the dev
    server (Windows) the fetch process is killed as well (fetch.pid)."""
    _write(os.path.join(sdir, "state"), state)
    pid = _pid(sdir)
    try:
        fetch_pid = int((_read(os.path.join(sdir, "fetch.pid")) or "").strip())
    except ValueError:
        fetch_pid = 0
    _kill(pid)
    _kill(fetch_pid)
    for _ in range(30):
        if not _alive(pid) and not _alive(fetch_pid):
            return
        time.sleep(0.1)
    _kill(pid, force=True)
    _kill(fetch_pid, force=True)


def _sids():
    try:
        names = os.listdir(root())
    except OSError:
        return []
    return [n for n in names if not n.startswith(".") and os.path.isdir(os.path.join(root(), n))]


def _running():
    return sum(1 for sid in _sids() if _reconcile(_dir(sid)) == "running")


class _Lock(object):
    """Serialises the starts (and the sweeps that stop transcodes) across processes."""

    def __enter__(self):
        os.makedirs(root(), mode=0o700, exist_ok=True)
        self.f = open(os.path.join(root(), ".lock"), "a+")
        if fcntl is not None:
            fcntl.flock(self.f.fileno(), fcntl.LOCK_EX)
        return self

    def __exit__(self, *exc):
        try:
            if fcntl is not None:
                fcntl.flock(self.f.fileno(), fcntl.LOCK_UN)
        finally:
            self.f.close()
        return False


def sweep():
    """Stops the transcodes that nobody asks for any more and the ones past the size cap. Every bl request runs it."""
    for sid in _sids():
        sdir = _dir(sid)
        if _reconcile(sdir) != "running":
            continue
        if time.time() - _touched(sdir) > IDLE_STOP:
            config.log("bl stop idle %s" % sid[:4])
            _stop(sdir, "stopped")
        elif _size(sdir) > CAP_BYTES:
            config.log("bl stop capped %s" % sid[:4])
            _stop(sdir, "capped")


def purge():
    """Removes the transcodes whose session file is gone (hls.purge calls this once a minute)."""
    for sid in _sids():
        if os.path.exists(hls._path(sid, ".json")):
            continue
        sdir = _dir(sid)
        if _reconcile(sdir) == "running":
            _stop(sdir, "stopped")
        shutil.rmtree(sdir, ignore_errors=True)


# ---------------------------------------------------------------------------------------------------------------------
# the upstream streams and the encoder command
# ---------------------------------------------------------------------------------------------------------------------

def _bandwidth(attrs):
    try:
        return int(hls.attr(attrs, "BANDWIDTH") or 0)
    except ValueError:
        return 0


def _frame_rate(attrs):
    try:
        f = float(hls.attr(attrs, "FRAME-RATE") or 0)
    except ValueError:
        f = 0.0
    return f if f > 0 else float(MAX_FPS)


def sources(sess, sid, audio_pref="", hl="ja"):
    """The upstream streams a transcode reads: the H.264 variant (the tallest at most MAX_SRC_HEIGHT, else the smallest
    above it), and the AAC-LC rendition of its audio (None when there is none; HE-AAC is never copied, it is re-encoded)."""
    up = hls.upstream_master(sess, sid)
    base = sess.get("hls") or ""

    def absolute(u):
        return u if (u.startswith("http://") or u.startswith("https://")) else urllib.parse.urljoin(base, u)

    avc = [(a, u) for a, u in up["variants"] if u and "avc1" in (hls.attr(a, "CODECS") or "")]
    if not avc:
        raise Unavailable("no H.264 variant")
    inside = [(a, u) for a, u in avc if 0 < hls.variant_height(a) <= MAX_SRC_HEIGHT]
    if inside:
        pick = max(inside, key=lambda x: (hls.variant_height(x[0]), _bandwidth(x[0])))
    else:
        pick = min(avc, key=lambda x: (hls.variant_height(x[0]) or 99999, _bandwidth(x[0])))

    lc_groups = [hls.attr(a, "AUDIO") for a, u in up["variants"] if "mp4a.40.2" in (hls.attr(a, "CODECS") or "")]
    group = hls.attr(pick[0], "AUDIO")
    if group not in lc_groups and lc_groups:
        group = lc_groups[0]
    audio = None
    if group:
        track = hls.choose_audio(sess.get("audioTracks") or [], audio_pref, hl)
        best = None
        for a, u in up["audio"]:
            if not u or hls.attr(a, "GROUP-ID") != group:
                continue
            cid = hls.attr(a, "YT-EXT-AUDIO-CONTENT-ID")
            if track and cid == track:
                score = 3
            elif not track and (hls.attr(a, "DEFAULT") or "").upper() == "YES":
                score = 2
            else:
                score = 1
            if best is None or score > best[0]:
                best = (score, absolute(u))
        if best is not None:
            audio = best[1]
    return {"video": absolute(pick[1]), "fps": _frame_rate(pick[0]), "audio": audio, "ua": sess["ua"],
            "height": hls.variant_height(pick[0])}


def fetch_argv(ff, src, start=0.0):
    """The fetch process: the upstream H.264 variant and the audio rendition, copied (not decoded) into one MPEG-TS on
    stdout. The encoder reads that from its stdin. A restart reads both from `start` seconds (-ss on each input)."""
    ua = src["ua"]
    ss = ["-ss", "%.3f" % start] if start > 0 else []
    argv = [ff, "-hide_banner", "-nostdin", "-nostats", "-loglevel", "warning", "-y",
            "-user_agent", ua, "-rw_timeout", RW_TIMEOUT] + ss + ["-i", src["video"]]
    if src["audio"]:
        argv += ["-user_agent", ua, "-rw_timeout", RW_TIMEOUT] + ss + ["-i", src["audio"]]
    argv += ["-map", "0:v:0"]
    if src["audio"]:
        argv += ["-map", "1:a:0"]
    argv += ["-c", "copy", "-f", "mpegts", "pipe:1"]
    return argv


def encoder_argv(ff, src, playlist="index.m3u8", first=0, offset=0.0):
    """The encoder's arguments: the MPEG-TS of fetch_argv on stdin, the Baseline HLS on disk. Run in the transcode's
    directory (relative segment names). A restart (first > 0) numbers its segments from `first` and shifts its
    timestamps by `offset` seconds, so that its segments continue the playlist's numbering and timeline."""
    out_fps = min(src["fps"], MAX_FPS)
    key = max(1, int(round(2 * out_fps)))       # a keyframe every 2 s: each 6 s segment starts with one
    argv = [ff, "-hide_banner", "-nostdin", "-nostats", "-loglevel", "warning", "-y", "-threads", "1",
            "-probesize", "5000000", "-analyzeduration", "10000000", "-f", "mpegts", "-i", "pipe:0"]
    argv += ["-map", "0:v:0"]
    if src["audio"]:
        argv += ["-map", "0:a:0"]
    argv += ["-threads", "1", "-c:v", "libx264", "-profile:v", "baseline", "-level", "3.0", "-preset", "ultrafast",
             "-tune", "fastdecode",
             "-x264-params", "ref=1:keyint=%d:min-keyint=%d:scenecut=0" % (key, key),
             "-vf", "scale=%d:%d:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=%s"
             % (OUT_W, OUT_H, hls.SWS_FLAGS),
             "-pix_fmt", "yuv420p"]
    if src["fps"] > MAX_FPS:
        argv += ["-r", str(MAX_FPS)]
    argv += ["-b:v", "500k", "-maxrate", "700k", "-bufsize", "1000k"]
    if src["audio"]:
        argv += ["-c:a", "aac", "-profile:a", "aac_low", "-b:a", "96k", "-ac", "2", "-ar", "44100"]
    avoid = "make_zero" if first == 0 else "make_non_negative"      # a restart keeps the offset it is given
    argv += ["-max_muxing_queue_size", "1024", "-avoid_negative_ts", avoid]
    if offset > 0:
        argv += ["-output_ts_offset", "%.3f" % offset]
    argv += ["-f", "hls", "-hls_time", str(SEG_SECONDS), "-hls_list_size", "0", "-hls_playlist_type", "event",
             "-hls_segment_type", "mpegts"]
    if first > 0:
        argv += ["-start_number", str(first)]
    argv += ["-hls_segment_filename", "%d.ts", playlist]
    return argv


def _spawn(sdir, fetch, encode, log):
    """The pipeline fetch | encode, in one process group (the shell on the server: killpg stops both)."""
    if os.name == "nt":
        # dev server only: two processes joined by a pipe in Python (no cmd quoting); fetch.pid is the second one
        flags = 0x00000008 | 0x00000200          # DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP
        f = subprocess.Popen(fetch, cwd=sdir, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=log,
                             creationflags=flags)
        p = subprocess.Popen(encode, cwd=sdir, stdin=f.stdout, stdout=log, stderr=subprocess.STDOUT,
                             creationflags=flags)
        f.stdout.close()
        _write(os.path.join(sdir, "fetch.pid"), str(f.pid))
        _CHILDREN[f.pid] = f
    else:
        pipeline = " ".join(shlex.quote(a) for a in fetch) + " | nice -n %d " % NICE + \
            " ".join(shlex.quote(a) for a in encode)
        script = '%s; rc=$?; echo "bl: pipeline exit $rc"; times; exit $rc' % pipeline
        p = subprocess.Popen(["/bin/sh", "-c", script], cwd=sdir, stdin=subprocess.DEVNULL, stdout=log,
                             stderr=subprocess.STDOUT, start_new_session=True, close_fds=True)
    _CHILDREN[p.pid] = p
    return p


def start(sid, sess, audio_pref="", hl="ja"):
    """Starts the transcode of `sid` unless one was started already. Raises Busy, Unavailable, HttpError or OSError."""
    sdir = _dir(sid)
    if os.path.isdir(sdir):
        return sdir
    ff = ffmpeg_path()
    fetch = fetch_path()
    if ff is None or fetch is None:
        raise Unavailable("no encoder or fetch build on the server")
    if not sess.get("hls"):
        raise Unavailable("no HLS for this video")
    src = sources(sess, sid, audio_pref, hl)          # network: outside the lock
    with _Lock():
        if os.path.isdir(sdir):
            return sdir
        sweep()
        if _running() >= MAX_RUNNING:
            raise Busy()
        os.makedirs(sdir, mode=0o700)
        _touch(sdir)
        with open(os.path.join(sdir, "ffmpeg.log"), "ab") as log:
            p = _spawn(sdir, fetch_argv(fetch, src), encoder_argv(ff, src), log)
        _write(os.path.join(sdir, "pid"), str(p.pid))
        _write(os.path.join(sdir, "state"), "running")
    config.log("bl start %s %dp fps=%.2f audio=%s" % (sid[:4], src["height"], src["fps"],
                                                     "yes" if src["audio"] else "no"))
    return sdir


# ---------------------------------------------------------------------------------------------------------------------
# serving
# ---------------------------------------------------------------------------------------------------------------------

def _upstream_starts(sess, url):
    """The start time (seconds) of each segment of an upstream media playlist, in order. Upstream segments begin with a
    keyframe, so a copy from one of them starts both the picture and the sound at the same point."""
    starts = []
    t = 0.0
    for line in hls._upstream(sess, url).splitlines():
        line = line.strip()
        if line.startswith("#EXTINF:"):
            try:
                dur = float(line[len("#EXTINF:"):].split(",")[0])
            except ValueError:
                continue
            starts.append(t)
            t += dur
    return starts


def restart(sid, sess, audio_pref="", hl="ja"):
    """Starts a stopped or failed transcode again from its first segment that was never made (the segments already made
    stay in the playlist). The first segment that was never made starts at `at` on the timeline. The new run copies the
    upstream from the upstream segment start at or before `at` (both streams, so the picture and the sound stay in step),
    numbers its segments on from `first` (-start_number) and places that start at `at` (-output_ts_offset). The frames
    from that start to `at` are shown again: at most one upstream segment. Returns the state; raises Busy (the two slots
    are taken), Unavailable, HttpError or OSError."""
    sdir = _dir(sid)
    ff = ffmpeg_path()
    fetch = fetch_path()
    if ff is None or fetch is None:
        raise Unavailable("no encoder or fetch build on the server")
    src = sources(sess, sid, audio_pref, hl)              # network: outside the lock
    starts = _upstream_starts(sess, src["video"])         # network: outside the lock
    with _Lock():
        st = _reconcile(sdir)
        if st not in ("stopped", "failed"):
            return st
        if _running() >= MAX_RUNNING:
            raise Busy()
        entries = _entries(_playlist(sdir))
        first = len(entries)                              # the first segment that was never made
        at = sum(d for d, _ in entries)                   # where it starts on the timeline
        k = max([s for s in starts if s <= at + 1e-6] or [at])     # the upstream segment start it copies from
        runs = _runs(sdir)
        name = "run%d.m3u8" % (len(runs) + 1)
        _write(os.path.join(sdir, "runs"), " ".join(runs + [name]))
        with open(os.path.join(sdir, "ffmpeg.log"), "ab") as log:
            log.write(("bl: restart %s at segment %d (%.3f s, from upstream %.3f s), run %d\n"
                       % (sid[:4], first, at, k, len(runs) + 1)).encode("ascii"))
            p = _spawn(sdir, fetch_argv(fetch, src, k), encoder_argv(ff, src, name, first, at), log)
        _write(os.path.join(sdir, "pid"), str(p.pid))
        _write(os.path.join(sdir, "state"), "running")
    config.log("bl restart %s at segment %d (%.1f s)" % (sid[:4], first, at))
    return "running"


def _listed(text):
    return set(l.strip() for l in text.splitlines() if l.strip() and not l.startswith("#"))


def _error(out, req, status, code, message):
    body = json.dumps({"error": {"code": code, "message": message, "status": status}}).encode("utf-8")
    out.write(("Status: %d %s\r\nContent-Type: application/json; charset=utf-8\r\nCache-Control: no-store\r\n"
               "Content-Length: %d\r\n\r\n" % (status, REASONS.get(status, "Error"), len(body))).encode("ascii"))
    if req.method != "HEAD":
        out.write(body)


def _start_args(req):
    """(audio preference, language) of a request: the same for the first start and for a restart."""
    hl = req.query.get("hl", "") or ""
    if not re.match(r"^[a-z]{2,3}(-[A-Za-z]{2,4})?$", hl):
        hl = "ja"
    return req.query.get("audio", "") or "", hl


def _revive(out, req, sess, sid, sdir):
    """A transcode that stopped (idle) or failed (killed) is started again, from its first segment that was never made:
    the phone then gets the rest of the video, not a 410. Returns the state after that (capped stays capped: the size
    cap is not raised); None after the error answer has been written."""
    st = _reconcile(sdir)
    if st not in ("stopped", "failed"):
        return st
    if len(_runs(sdir)) >= RUNS_MAX:
        _error(out, req, 410, "gone", "transcode %s after %d runs" % (st, RUNS_MAX))
        return None
    audio, hl = _start_args(req)
    try:
        return restart(sid, sess, audio, hl)
    except Busy:
        _error(out, req, 503, "busy", "two transcodes are running; try again later")
    except Unavailable as e:
        _error(out, req, 501, "unavailable", e.message)
    except HttpError as e:
        if e.status == 404:
            _error(out, req, 501, "unavailable", "no upstream playlist")
        else:
            _error(out, req, 502, "http", "upstream HTTP %d" % e.status)
    except OSError:
        _error(out, req, 502, "http", "upstream unreachable")
    return None


def _ensure_started(out, req, sess, sid):
    """Starts the transcode of the session (once). False after the error answer has been written."""
    audio, hl = _start_args(req)
    try:
        start(sid, sess, audio, hl)
    except Busy:
        _error(out, req, 503, "busy", "two transcodes are running; try again later")
        return False
    except Unavailable as e:
        _error(out, req, 501, "unavailable", e.message)
        return False
    except HttpError as e:
        if e.status == 404:
            _error(out, req, 501, "unavailable", "no upstream playlist")
        else:
            _error(out, req, 502, "http", "upstream HTTP %d" % e.status)
        return False
    except OSError:
        _error(out, req, 502, "http", "upstream unreachable")
        return False
    return True


def _playlist_answer(out, req, sess, sid, sdir):
    if not _ensure_started(out, req, sess, sid):
        return
    if _revive(out, req, sess, sid, sdir) is None:
        return
    deadline = time.time() + PLAYLIST_WAIT
    while True:
        _touch(sdir)
        st = _reconcile(sdir)
        text = _playlist(sdir)
        if st != "running" or text.count("#EXTINF:") >= 2 or time.time() > deadline:
            break
        time.sleep(0.25)
    if st in ("stopped", "capped", "failed"):
        return _error(out, req, 410, "gone", "transcode %s" % st)
    if "#EXTINF:" not in text:
        return _error(out, req, 503, "encoding", "no segment yet")
    body = text.encode("utf-8")
    out.write(("Status: 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\nCache-Control: no-store\r\n"
               "Content-Length: %d\r\n\r\n" % len(body)).encode("ascii"))
    if req.method != "HEAD":
        out.write(body)


def _parse_range(value, size):
    """(start, end) of a single `bytes=` range, None for no range, False when it is not satisfiable."""
    if not value:
        return None
    m = re.match(r"^bytes=(\d*)-(\d*)$", value.strip())
    if not m or (m.group(1) == "" and m.group(2) == ""):
        return None
    if m.group(1) == "":
        n = int(m.group(2))
        if n == 0:
            return False
        a, b = max(0, size - n), size - 1
    else:
        a = int(m.group(1))
        b = int(m.group(2)) if m.group(2) else size - 1
        b = min(b, size - 1)
    if a > b or a >= size:
        return False
    return a, b


MASTER = ("#EXTM3U\n"
          "#EXT-X-STREAM-INF:BANDWIDTH=%d,RESOLUTION=%dx%d,CODECS=\"avc1.42001e,mp4a.40.2\"\n"
          "index.m3u8\n") % (800000, OUT_W, OUT_H)


def _master_answer(out, req, sess, sid, sdir):
    """master.m3u8: one variant (index.m3u8) with its RESOLUTION. The movie player takes its picture size from it (a
    bare media playlist gives it 853x480 on the iPhone 3G). It starts the transcode like the playlist does."""
    ok = _ensure_started(out, req, sess, sid)
    if not ok:
        return
    st = _revive(out, req, sess, sid, sdir)
    if st is None:
        return
    if st in ("stopped", "capped", "failed"):
        return _error(out, req, 410, "gone", "transcode %s" % st)
    body = MASTER.encode("utf-8")
    out.write(("Status: 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\nCache-Control: no-store\r\n"
               "Content-Length: %d\r\n\r\n" % len(body)).encode("ascii"))
    if req.method != "HEAD":
        out.write(body)


def _segment_answer(out, req, sess, sid, sdir, name):
    path = os.path.join(sdir, name)
    if name not in _listed(_playlist(sdir)) and _reconcile(sdir) in ("stopped", "failed"):
        if _revive(out, req, sess, sid, sdir) is None:
            return
    deadline = time.time() + SEGMENT_WAIT
    while True:
        _touch(sdir)
        st = _reconcile(sdir)
        listed = name in _listed(_playlist(sdir))
        if listed and os.path.isfile(path):
            break
        if not listed and st != "running":
            if st in ("stopped", "capped", "failed"):
                return _error(out, req, 410, "gone", "transcode %s" % st)
            return _error(out, req, 404, "notfound", "no such segment")
        if time.time() > deadline:
            return _error(out, req, 503, "encoding", "segment not yet made")
        time.sleep(0.25)
    size = os.path.getsize(path)
    rng = _parse_range(req.env.get("HTTP_RANGE", ""), size)
    if rng is False:
        out.write(("Status: 416 Range Not Satisfiable\r\nContent-Range: bytes */%d\r\nContent-Length: 0\r\n\r\n"
                   % size).encode("ascii"))
        return
    if rng is None:
        a, b, status = 0, size - 1, 200
        head = "Status: 200 OK\r\n"
    else:
        a, b = rng
        status = 206
        head = "Status: 206 Partial Content\r\nContent-Range: bytes %d-%d/%d\r\n" % (a, b, size)
    length = (b - a + 1) if size else 0
    out.write((head + "Content-Type: video/mp2t\r\nCache-Control: private, max-age=3600\r\nAccept-Ranges: bytes\r\n"
               "Content-Length: %d\r\n\r\n" % length).encode("ascii"))
    if req.method == "HEAD" or length == 0:
        return
    with open(path, "rb") as f:
        f.seek(a)
        left = length
        while left > 0:
            chunk = f.read(min(65536, left))
            if not chunk:
                break
            out.write(chunk)
            left -= len(chunk)


def serve(req, out, sess, sid, rest):
    """GET|HEAD hls/<sid>/bl/<rest> (rest = index.m3u8 or <n>.ts)."""
    sweep()
    sdir = _dir(sid)
    if rest == "master.m3u8":
        return _master_answer(out, req, sess, sid, sdir)
    if rest == "index.m3u8":
        return _playlist_answer(out, req, sess, sid, sdir)
    m = re.match(r"^(\d{1,6})\.ts$", rest)
    if not m:
        return _error(out, req, 404, "notfound", "no such media")
    if not os.path.isdir(sdir):
        return _error(out, req, 404, "notfound", "no transcode for this session")
    return _segment_answer(out, req, sess, sid, sdir, m.group(1) + ".ts")
