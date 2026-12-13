"""Baseline H.264 for the iPhone 3G.

The 3G's hardware decoder takes H.264 Baseline only (<= 640x480, <= 1.5 Mbps) with AAC-LC audio, and YouTube serves
only Main and High profile H.264 (measured on 4 videos, 2026-12-12: itag 18 is Main 3.0, HLS and DASH too). So for a
video the server resolved, ffmpeg reads the upstream H.264 variant (at most 360p) and the AAC-LC audio rendition from
googlevideo and writes a Baseline HLS into cache/bl/<sid>/: MPEG-TS segments on a fixed grid of 6 s (the same number of
frames each: 6.006 s at 23.976 fps, 6.000 s at 25 and 30 fps).

Served (PATH_INFO under hls/<sid>/bl/):
  index.m3u8   the playlist: a complete VOD playlist from the start (every segment listed with its duration, then
               #EXT-X-ENDLIST), computed from the video's length before any segment exists (plan.json)
  <n>.ts       one segment (a single Range is supported); it is waited for (SEGMENT_WAIT) or made by a run that starts there

Rules:
- The grid: segment n holds the frames from n * L (L = the segment length in seconds). The encoder forces its keyframes
  on that grid, x264's keyint is the same frame count with scenecut 0, and the output has a constant frame rate (a gap in
  the source is filled), so every segment has exactly `frames` frames. The playlist lists L for every segment but the last.
- A run is fed from local playlists that start at an upstream segment (never at a seek point: a copy that seeks lands on
  an earlier keyframe than asked). The video starts at the upstream segment that holds the run's first segment, the audio
  at the audio segment that holds that video start, and the video is offset so that both begin at the audio's start. The
  encoder drops the frames before the run's first segment, so the timeline is the same in every run.
- The first transcode of a session starts with its first request (the master or the playlist), at segment 0. A request
  for a segment that is not made yet waits for the run that makes it, when that run is at most AHEAD_SEGMENTS away;
  otherwise (a seek, or a run that stopped or failed) a new run starts at that segment (at most RUNS_MAX runs per
  session, after that 410). A segment that is not made within SEGMENT_WAIT answers 503. The runs share the session's
  folder; a segment appears under its name only when it is complete (temp_file).
- At most MAX_RUNNING transcodes run at a time; a request that would start another one answers 503.
- A transcode stops when no request for its files arrived for IDLE_STOP seconds, or when its output passes CAP_BYTES.
  Every bl request first checks all transcodes (sweep). A capped one answers 410 for the segments never made.
- cache/bl/<sid> is deleted with the session (hls.purge calls purge()).
- Live streams and videos without an H.264 variant or a duration are not transcoded.

On the server (FreeBSD) the transcode is `/bin/sh -c 'fetch | nice -n 10 encoder'` in its own process group, so that one
killpg stops both; the shell's `times` output at the end of ffmpeg.log is the CPU time. The Windows branch (the dev
server only) starts ffmpeg directly and uses taskkill / tasklist.
"""
import json
import math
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
RUNS_MAX = 8                         # runs of one session (the first, then one per restart); after that 410
SEGMENT_WAIT = 20.0                  # a segment that is not made yet is waited for this long (then 503)
AHEAD_SEGMENTS = 8                   # a run this close before a requested segment is waited for, not restarted
SEG_SECONDS = 6
MAX_SRC_HEIGHT = 360                 # the upstream H.264 variant that is read
OUT_W, OUT_H = 480, 270              # the 3G shows 480x270 (16:9) inside its 640x480 limit
MAX_FPS = 30
NICE = 10
RW_TIMEOUT = "20000000"              # microseconds, for each read from googlevideo
PROTOCOLS = "file,http,https,tcp,tls,crypto"   # the local playlists of a run name the upstream segments by https

REASONS = {200: "OK", 206: "Partial Content", 404: "Not Found", 410: "Gone", 416: "Range Not Satisfiable",
           501: "Not Implemented", 502: "Bad Gateway", 503: "Service Unavailable"}


class Busy(Exception):
    """MAX_RUNNING transcodes are running."""


class Gone(Exception):
    """RUNS_MAX runs have been started for this session."""


class Unavailable(Exception):
    """No transcode for this video: no encoder, no H.264 variant, no HLS, no duration."""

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
    """The `play` answer offers the baseline rendition: an HLS video that is not live, with a duration (the playlist is
    complete from the start), and both encoders."""
    try:
        duration = float(info.get("duration") or 0)
    except (TypeError, ValueError):
        duration = 0.0
    return (bool(info.get("hlsURL")) and not info.get("isLive") and not info.get("isLiveNow") and duration > 0
            and ffmpeg_path() is not None and fetch_path() is not None)


# ---------------------------------------------------------------------------------------------------------------------
# the grid, the plan and the playlist
# ---------------------------------------------------------------------------------------------------------------------

def grid(src_fps):
    """(output frame rate, frames per segment, segment length in seconds): SEG_SECONDS of frames, so every segment has the
    same number of frames and starts on a frame boundary of the grid."""
    try:
        fps = float(src_fps or 0)
    except (TypeError, ValueError):
        fps = 0.0
    out = min(fps, float(MAX_FPS)) if fps > 0 else float(MAX_FPS)
    frames = int(round(SEG_SECONDS * out))
    return out, frames, frames / out


def make_plan(duration, src_fps):
    """The plan of a video, cut on the frame grid: its frames are round(duration x the output rate). Segment i holds the
    frames i*frames .. i*frames+frames-1; the last segment holds what is left (`last`, in seconds)."""
    out, frames, L = grid(src_fps)
    total = max(1, int(round(duration * out)))
    n = max(1, -(-total // frames))                     # ceil(total / frames)
    last = (total - (n - 1) * frames) / out
    return {"segments": n, "L": L, "last": last, "fps": out, "frames": frames, "total_frames": total,
            "duration": duration}


def _plan(sdir):
    """The plan written when the transcode started (plan.json), or None."""
    try:
        with open(os.path.join(sdir, "plan.json"), "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def _vod_playlist(plan):
    """The playlist the phone reads: VOD, complete, every segment with its duration, #EXT-X-ENDLIST."""
    n = plan["segments"]
    lines = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:%d" % int(round(plan["L"])),
             "#EXT-X-MEDIA-SEQUENCE:0", "#EXT-X-PLAYLIST-TYPE:VOD"]
    for i in range(n):
        lines.append("#EXTINF:%.6f," % (plan["L"] if i < n - 1 else plan["last"]))
        lines.append("%d.ts" % i)
    lines.append("#EXT-X-ENDLIST")
    return "\n".join(lines) + "\n"


def _runs_list(sdir):
    """The segment each run of the session started at, in order (the file `runs`)."""
    out = []
    for tok in (_read(os.path.join(sdir, "runs")) or "").split():
        try:
            out.append(int(tok))
        except ValueError:
            pass
    return out


def _run_start(sdir):
    """The segment the current run started at (the file `run`), or None."""
    try:
        return int((_read(os.path.join(sdir, "run")) or "").strip())
    except ValueError:
        return None


def _made(sdir, n):
    """Segment n exists and is complete (the encoder renames it into place when it is)."""
    try:
        return os.path.getsize(os.path.join(sdir, "%d.ts" % n)) > 0
    except OSError:
        return False


def _progress(sdir, a, n):
    """How many segments the run that starts at `a` has made, in order: the next one it makes is a + this."""
    c = 0
    while a + c < n and _made(sdir, a + c):
        c += 1
    return c


# ---------------------------------------------------------------------------------------------------------------------
# files and processes (each transcode lives in cache/bl/<sid>/)
#   state     running | done | stopped | capped | failed
#   pid       the process group leader (the shell on the server, ffmpeg on Windows)
#   touch     its mtime is the time of the last request for the session's bl files
#   plan.json the segments of the video (see make_plan); run, runs: the runs' start segments
#   v<k>.m3u8, a<k>.m3u8 the local playlists of run k (see _local_playlist); run<k>.m3u8 the encoder's own playlist
#   <n>.ts, ffmpeg.log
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
    """The state of a transcode, from its state file and its process. A run whose process has ended is done when every
    segment of the plan is made, and failed otherwise."""
    st = _state(sdir)
    if st == "":
        return "failed"
    if st != "running":
        return st
    if _alive(_pid(sdir)):
        return "running"
    plan = _plan(sdir)
    complete = plan is not None and all(_made(sdir, i) for i in range(plan["segments"]))
    st = "done" if complete else "failed"
    _write(os.path.join(sdir, "state"), st)
    # the shell wrapper prints "bl: pipeline exit N" last (137 = killed): kept in the log for the next time
    m = re.findall(r"bl: pipeline exit (\d+)", _read(os.path.join(sdir, "ffmpeg.log")) or "")
    config.log("bl %s %s exit %s" % (st, os.path.basename(sdir)[:4], m[-1] if m else "?"))
    return st


def _stop(sdir, state):
    """Ends a transcode: SIGTERM to its process group, SIGKILL after 3 s. On the dev server (Windows) the fetch process is
    killed as well (fetch.pid)."""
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


def _segments(sess, url):
    """The segments of an upstream media playlist: [(start, duration, absolute URL)] in order, and the total duration in
    seconds. The start is the segment's time on the upstream's own clock (the sum of the durations before it)."""
    out = []
    t = 0.0
    dur = None
    for raw in hls._upstream(sess, url).splitlines():
        line = raw.strip()
        if line.startswith("#EXTINF:"):
            try:
                dur = float(line[len("#EXTINF:"):].split(",")[0])
            except ValueError:
                dur = None
        elif line and not line.startswith("#") and dur is not None:
            out.append((t, dur, urllib.parse.urljoin(url, line)))
            t += dur
            dur = None
    return out, t


def _index_at(segs, t):
    """The index of the segment that holds time t: the last one that starts at or before it."""
    k = 0
    for idx, seg in enumerate(segs):
        if seg[0] <= t + 1e-6:
            k = idx
        else:
            break
    return k


def _local_playlist(sdir, name, segs, first):
    """A local media playlist of the upstream segments from index `first` on. The copy reads it instead of the upstream
    playlist, so it starts exactly at that segment: an input seek on the upstream playlist lands on an earlier keyframe."""
    rest = segs[first:]
    target = max([int(math.ceil(d)) for _, d, _ in rest] or [SEG_SECONDS])
    lines = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:%d" % target, "#EXT-X-MEDIA-SEQUENCE:%d" % first,
             "#EXT-X-PLAYLIST-TYPE:VOD"]
    for _, d, u in rest:
        lines.append("#EXTINF:%.6f," % d)
        lines.append(u)
    lines.append("#EXT-X-ENDLIST")
    path = os.path.join(sdir, name)
    _write(path, "\n".join(lines) + "\n")
    return path


def _input_opts():
    # No -user_agent: a local playlist does not take it (ffmpeg refuses the option on a file), and googlevideo serves the
    # segments to the default agent as well (measured 2026-12-13: the same 200 and bytes with either).
    return ["-protocol_whitelist", PROTOCOLS, "-rw_timeout", RW_TIMEOUT]


def fetch_argv(ff, src, video_playlist, audio_playlist=None, offset=0.0):
    """The fetch process: the upstream H.264 variant and the audio rendition, copied (not decoded) into one MPEG-TS on
    stdout (the encoder reads it from its stdin). Each comes from its local playlist (_local_playlist). `offset` moves the
    video's timeline forward, so that the video and the audio share one zero (see run_at)."""
    argv = [ff, "-hide_banner", "-nostdin", "-nostats", "-loglevel", "warning", "-y"]
    if offset > 0:
        argv += ["-itsoffset", "%.6f" % offset]
    argv += _input_opts() + ["-i", video_playlist]
    if audio_playlist:
        argv += _input_opts() + ["-i", audio_playlist]
    argv += ["-map", "0:v:0"]
    if audio_playlist:
        argv += ["-map", "1:a:0"]
    argv += ["-c", "copy", "-f", "mpegts", "pipe:1"]
    return argv


def encoder_argv(ff, src, playlist, first=0, trim=0.0):
    """The encoder's arguments: the MPEG-TS of fetch_argv on stdin, the Baseline HLS on disk, in the transcode's directory.
    A run that starts at segment `first` drops the frames before it: `trim` seconds after the start of its input (the -ss
    is an output option, so the frames are decoded and dropped), and numbers its segments from `first`. The keyframes are
    forced on the grid (expr: n * L) and x264's keyint is the same frame count, with scenecut 0: no other keyframe can cut
    a segment. The frame rate is constant (-r, -fps_mode cfr): a gap in the source is filled. temp_file: a segment appears
    under its name only when it is complete."""
    out_fps, frames, L = grid(src["fps"])
    argv = [ff, "-hide_banner", "-nostdin", "-nostats", "-loglevel", "warning", "-y", "-threads", "1",
            "-probesize", "5000000", "-analyzeduration", "10000000", "-f", "mpegts", "-i", "pipe:0",
            "-map", "0:v:0"]
    if src["audio"]:
        argv += ["-map", "0:a:0"]
    argv += ["-threads", "1", "-c:v", "libx264", "-profile:v", "baseline", "-level", "3.0", "-preset", "ultrafast",
             "-tune", "fastdecode",
             "-x264-params", "ref=1:keyint=%d:min-keyint=%d:scenecut=0" % (frames, frames),
             "-force_key_frames", "expr:gte(t,n_forced*%.6f-0.002)" % L,
             "-vf", "scale=%d:%d:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=%s"
             % (OUT_W, OUT_H, hls.SWS_FLAGS),
             "-pix_fmt", "yuv420p", "-r", "%.6f" % out_fps, "-fps_mode", "cfr"]
    argv += ["-b:v", "500k", "-maxrate", "700k", "-bufsize", "1000k"]
    if src["audio"]:
        argv += ["-c:a", "aac", "-profile:a", "aac_low", "-b:a", "96k", "-ac", "2", "-ar", "44100"]
    argv += ["-max_muxing_queue_size", "1024",
             "-avoid_negative_ts", "make_zero" if first == 0 else "make_non_negative"]
    if trim > 0:
        argv += ["-ss", "%.6f" % trim]
    argv += ["-f", "hls", "-hls_time", "%.6f" % (L * 0.98), "-hls_list_size", "0", "-hls_segment_type", "mpegts",
             "-hls_flags", "temp_file"]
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
    """Starts the transcode of `sid` (its plan, and a first run at segment 0) unless one was started already. Raises Busy,
    Unavailable, HttpError or OSError."""
    sdir = _dir(sid)
    if os.path.isdir(sdir):
        return sdir
    ff = ffmpeg_path()
    fetch = fetch_path()
    if ff is None or fetch is None:
        raise Unavailable("no encoder or fetch build on the server")
    if not sess.get("hls"):
        raise Unavailable("no HLS for this video")
    try:
        duration = float(sess.get("duration") or 0)
    except (TypeError, ValueError):
        duration = 0.0
    if duration <= 0:
        raise Unavailable("no duration for this video")
    src = sources(sess, sid, audio_pref, hl)          # network: outside the lock
    segs_v, total = _segments(sess, src["video"])     # network
    if not segs_v:
        raise Unavailable("no upstream segments for this video")
    segs_a = _segments(sess, src["audio"])[0] if src["audio"] else []
    if total > 0:                                     # the video's own length (its upstream playlist) when it has one
        duration = total
    plan = make_plan(duration, src["fps"])
    with _Lock():
        if os.path.isdir(sdir):
            return sdir
        sweep()
        if _running() >= MAX_RUNNING:
            raise Busy()
        os.makedirs(sdir, mode=0o700)
        try:
            _touch(sdir)
            _write(os.path.join(sdir, "plan.json"), json.dumps(plan))
            _write(os.path.join(sdir, "runs"), "0")
            _write(os.path.join(sdir, "run"), "0")
            vpath = _local_playlist(sdir, "v1.m3u8", segs_v, 0)
            apath = _local_playlist(sdir, "a1.m3u8", segs_a, 0) if segs_a else None
            with open(os.path.join(sdir, "ffmpeg.log"), "ab") as log:
                p = _spawn(sdir, fetch_argv(fetch, src, vpath, apath, 0.0),
                           encoder_argv(ff, src, "run1.m3u8", 0, 0.0), log)
            _write(os.path.join(sdir, "pid"), str(p.pid))
            _write(os.path.join(sdir, "state"), "running")
        except BaseException:
            shutil.rmtree(sdir, ignore_errors=True)   # no half-made transcode: the next request starts it again
            raise
    config.log("bl start %s %dp fps=%.2f audio=%s segments=%d" % (sid[:4], src["height"], src["fps"],
                                                                 "yes" if src["audio"] else "no", plan["segments"]))
    return sdir


# ---------------------------------------------------------------------------------------------------------------------
# runs that start at a segment (a seek, or a run that stopped or failed)
# ---------------------------------------------------------------------------------------------------------------------

def run_at(sid, sess, n, audio_pref="", hl="ja"):
    """Starts a run that makes segment n and the ones after it. The run that is still going is stopped first (it is a seek:
    the segments it made stay). The video is read from the upstream segment that holds the start `at` of segment n, the
    audio from the audio segment that holds the start of that video segment (the copy starts there, not at a seek point).
    The video is offset by the difference of the two starts, so both begin at the audio's start; the encoder drops the
    frames before `at` (half a frame early, so the frame that starts the segment is kept) and numbers its segments from n.
    Returns the state; raises Busy, Gone, Unavailable, HttpError or OSError."""
    sdir = _dir(sid)
    ff = ffmpeg_path()
    fetch = fetch_path()
    if ff is None or fetch is None:
        raise Unavailable("no encoder or fetch build on the server")
    if _plan(sdir) is None:
        raise Unavailable("no plan for this transcode")
    src = sources(sess, sid, audio_pref, hl)                 # network: outside the lock
    out_fps, frames, L = grid(src["fps"])
    at = n * L
    segs_v = _segments(sess, src["video"])[0]                # network: outside the lock
    if not segs_v:
        raise Unavailable("no upstream segments for this video")
    segs_a = _segments(sess, src["audio"])[0] if src["audio"] else []
    i = _index_at(segs_v, at)
    if segs_a:
        j = _index_at(segs_a, segs_v[i][0])
        base = segs_a[j][0]
        offset = segs_v[i][0] - base
    else:
        j = 0
        base = segs_v[i][0]
        offset = 0.0
    trim = max(0.0, at - base - 0.5 / out_fps)
    with _Lock():
        runs = _runs_list(sdir)
        if len(runs) >= RUNS_MAX:
            raise Gone()
        if _state(sdir) == "running":
            _stop(sdir, "stopped")
        sweep()
        if _running() >= MAX_RUNNING:
            raise Busy()
        k = len(runs) + 1
        name = "run%d.m3u8" % k
        _write(os.path.join(sdir, "runs"), " ".join(str(r) for r in runs + [n]))
        _write(os.path.join(sdir, "run"), str(n))
        vpath = _local_playlist(sdir, "v%d.m3u8" % k, segs_v, i)
        apath = _local_playlist(sdir, "a%d.m3u8" % k, segs_a, j) if segs_a else None
        with open(os.path.join(sdir, "ffmpeg.log"), "ab") as log:
            log.write(("bl: run at segment %d (%.3f s; video segment %d at %.3f s, audio segment %d at %.3f s, "
                       "offset %.3f s, trim %.3f s), run %d\n"
                       % (n, at, i, segs_v[i][0], j, base, offset, trim, k)).encode("ascii"))
            p = _spawn(sdir, fetch_argv(fetch, src, vpath, apath, offset), encoder_argv(ff, src, name, n, trim), log)
        _write(os.path.join(sdir, "pid"), str(p.pid))
        _write(os.path.join(sdir, "state"), "running")
    _touch(sdir)
    config.log("bl run %s at segment %d (%.1f s)" % (sid[:4], n, at))
    return "running"


# ---------------------------------------------------------------------------------------------------------------------
# serving
# ---------------------------------------------------------------------------------------------------------------------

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
    """The VOD playlist: answered at once (it does not depend on the encoder); the first run is started here."""
    if not _ensure_started(out, req, sess, sid):
        return
    plan = _plan(sdir)
    if plan is None:
        return _error(out, req, 503, "encoding", "no plan yet")
    _touch(sdir)
    body = _vod_playlist(plan).encode("utf-8")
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
    if not _ensure_started(out, req, sess, sid):
        return
    body = MASTER.encode("utf-8")
    out.write(("Status: 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\nCache-Control: no-store\r\n"
               "Content-Length: %d\r\n\r\n" % len(body)).encode("ascii"))
    if req.method != "HEAD":
        out.write(body)


def _segment_answer(out, req, sess, sid, sdir, n):
    """Segment n: served when it is made. A segment that is not made yet is waited for (SEGMENT_WAIT) while a run is close
    enough to make it; otherwise a run starts at it (a seek, or a run that stopped or failed)."""
    plan = _plan(sdir)
    if plan is None:
        return _error(out, req, 503, "encoding", "no plan yet")
    if n >= plan["segments"]:
        return _error(out, req, 404, "notfound", "no such segment")
    path = os.path.join(sdir, "%d.ts" % n)
    audio, hl = _start_args(req)
    deadline = time.time() + SEGMENT_WAIT
    decided = False
    while not _made(sdir, n):
        _touch(sdir)
        st = _reconcile(sdir)
        if st == "capped":
            return _error(out, req, 410, "gone", "transcode capped")
        if not decided or st in ("stopped", "failed"):
            decided = True
            a = _run_start(sdir)
            covers = (st == "running" and a is not None
                      and a <= n <= a + _progress(sdir, a, plan["segments"]) + AHEAD_SEGMENTS)
            if not covers:
                try:
                    run_at(sid, sess, n, audio, hl)
                except Busy:
                    return _error(out, req, 503, "busy", "two transcodes are running; try again later")
                except Gone:
                    return _error(out, req, 410, "gone", "transcode restarted %d times" % RUNS_MAX)
                except Unavailable as e:
                    return _error(out, req, 501, "unavailable", e.message)
                except HttpError as e:
                    if e.status == 404:
                        return _error(out, req, 501, "unavailable", "no upstream playlist")
                    return _error(out, req, 502, "http", "upstream HTTP %d" % e.status)
                except OSError:
                    return _error(out, req, 502, "http", "upstream unreachable")
        if st == "done":                  # every segment is made: this one is not there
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
    """GET|HEAD hls/<sid>/bl/<rest> (rest = master.m3u8, index.m3u8 or <n>.ts)."""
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
    return _segment_answer(out, req, sess, sid, sdir, int(m.group(1)))
