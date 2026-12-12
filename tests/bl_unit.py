"""The limits of the baseline transcodes (srv/podtube/bl.py) with a fake encoder, so they can be timed exactly:
two transcodes at a time (a third answers 503), the idle stop (no request for IDLE_STOP s), the output cap, the 410 answers
after a stop, the purge with the session, the Range parsing. Runs on Windows and on the server (python3 -I).

usage: python -I tests/bl_unit.py      (exit code = number of failed checks; a temporary PT_HOME is used)
"""
import io
import json
import os
import shutil
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SRV = os.path.join(os.path.dirname(HERE), "srv")
sys.path.insert(0, SRV)
TMP = tempfile.mkdtemp(prefix="blunit-")
os.environ["PT_HOME"] = TMP
sys.dont_write_bytecode = True

from podtube import bl, config, hls  # noqa: E402

FAILS = []


def check(ok, label, detail=""):
    print("%s %s%s" % ("PASS" if ok else "FAIL", label, (" - " + detail) if detail else ""))
    if not ok:
        FAILS.append(label)
    return ok


class Req(object):
    def __init__(self, method="GET", rng=None):
        self.method = method
        self.env = {"HTTP_RANGE": rng} if rng else {}
        self.query = {}


# A fake encoder: writes a segment every 0.5 s into its directory and, after `seconds`, the end of the playlist.
FAKE = r'''
import os, sys, time
secs = float(sys.argv[1])
seg_s = float(sys.argv[2]) if len(sys.argv) > 2 else 0.5
seg_bytes = int(sys.argv[3]) if len(sys.argv) > 3 else 2000
lines = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:6", "#EXT-X-MEDIA-SEQUENCE:0",
         "#EXT-X-PLAYLIST-TYPE:EVENT"]
def write():
    tmp = "index.m3u8.tmp"
    with open(tmp, "w") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(tmp, "index.m3u8")
n = 0
t0 = time.time()
while time.time() - t0 < secs:
    with open("%d.ts" % n, "wb") as f:
        f.write(b"\x47" * seg_bytes)
    lines.append("#EXTINF:%.6f," % seg_s)
    lines.append("%d.ts" % n)
    write()
    n += 1
    time.sleep(seg_s)
lines.append("#EXT-X-ENDLIST")
write()
'''


def fake_argv(seconds, seg_s=0.5, seg_bytes=2000):
    return [sys.executable, "-c", FAKE, str(seconds), str(seg_s), str(seg_bytes)]


REAL_ENCODER = bl.encoder_argv          # the real command, checked in step 9
CURRENT = [None]                        # the fake encoder command of the next start
bl.encoder_argv = lambda ff, src: CURRENT[0]
bl.ffmpeg_path = lambda: sys.executable
REAL_FETCH = bl.fetch_argv                       # the real fetch command, checked in step 9
bl.fetch_path = lambda: sys.executable
bl.fetch_argv = lambda ff, src: [sys.executable, "-c", "import sys; sys.exit(0)"]   # the fetch ends at once here
bl.sources = lambda sess, sid, audio_pref="", hl="ja": {"video": "x", "fps": 30.0, "audio": None, "ua": "x",
                                                        "height": 360}
SESS = {"ua": "x", "hls": "https://example.invalid/master.m3u8", "audioTracks": []}


def new_sid(args_for_encoder):
    """A session file (so purge sees it); the encoder command that its next start uses."""
    sid = hls.new_session({"videoId": "dQw4w9WgXcQ", "hlsURL": "https://example.invalid/master.m3u8", "client": "visionos",
                           "videoURL": None, "progressiveURL": None, "captions": [], "audioTracks": [],
                           "duration": 213, "isLive": False})
    CURRENT[0] = args_for_encoder
    return sid


def serve(sid, rest, method="GET", rng=None):
    out = io.BytesIO()
    sess = dict(SESS)
    bl.serve(Req(method, rng), out, sess, sid, rest)
    raw = out.getvalue()
    head, _, body = raw.partition(b"\r\n\r\n")
    status = int(head.split(b" ")[1]) if head.startswith(b"Status: ") else 0
    if head.startswith(b"Status: "):
        status = int(head.split(b" ")[1])
    return status, head.decode("latin-1"), body


def state(sid):
    return bl._reconcile(bl._dir(sid))


def wait_for(fn, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.2)
    return fn()


def main():
    print("PT_HOME %s (temporary)" % TMP)
    config.ensure_dirs()
    # 1. two at a time; a third is refused
    a = new_sid(fake_argv(60))
    b = new_sid(fake_argv(60))
    c = new_sid(fake_argv(60))
    bl.start(a, SESS)
    bl.start(b, SESS)
    check(bl._running() == 2, "two transcodes run", "running %d" % bl._running())
    try:
        bl.start(c, SESS)
        check(False, "a third transcode is refused (503)")
    except bl.Busy:
        check(True, "a third transcode is refused (503)")
    st, head, body = serve(c, "index.m3u8")
    check(st == 503 and b'"busy"' in body, "the third playlist answers 503 busy", "HTTP %d" % st)

    # 2. the playlist answers with two segments and the segments are served
    st, head, body = serve(a, "index.m3u8")
    check(st == 200 and body.count(b"#EXTINF") >= 2, "playlist answers 200 with two segments", "HTTP %d" % st)
    check(b"application/vnd.apple.mpegurl" in head.encode("latin-1"), "playlist content type")
    st, head, body = serve(a, "master.m3u8")
    check(st == 200 and b"RESOLUTION=480x270" in body and b"\nindex.m3u8" in body,
          "master playlist: one variant (index.m3u8) with RESOLUTION=480x270", "HTTP %d" % st)
    st, head, body = serve(a, "0.ts")
    check(st == 200 and len(body) == 2000 and b"video/mp2t" in head.encode("latin-1"), "segment 0 served", "HTTP %d" % st)
    st, head, body = serve(a, "0.ts", rng="bytes=10-19")
    check(st == 206 and len(body) == 10 and b"Content-Range: bytes 10-19/2000" in head.encode("latin-1"),
          "a Range of a segment (206)", "HTTP %d" % st)
    st, head, body = serve(a, "0.ts", method="HEAD")
    check(st == 200 and body == b"", "HEAD of a segment: headers only")
    st, head, body = serve(a, "bad.ts")
    check(st == 404, "a segment name that is not a number is 404", "HTTP %d" % st)

    # 3. idle stop: no request for IDLE_STOP seconds stops the transcode; its answers are then 410
    bl.IDLE_STOP = 2
    time.sleep(3)
    bl.sweep()
    check(state(a) == "stopped" and state(b) == "stopped", "idle transcodes stop", "%s %s" % (state(a), state(b)))
    st, head, body = serve(a, "index.m3u8")
    check(st == 410 and b'"gone"' in body, "a stopped transcode answers 410 for its playlist", "HTTP %d" % st)
    st, head, body = serve(a, "master.m3u8")
    check(st == 410, "a stopped transcode answers 410 for its master playlist", "HTTP %d" % st)
    st, head, body = serve(a, "500.ts")
    check(st == 410, "a segment that was never made after a stop is 410", "HTTP %d" % st)
    bl.IDLE_STOP = 90
    check(bl._running() == 0, "no transcode runs after the stops")

    # 4. the slot is free again: a new session starts
    d = new_sid(fake_argv(3))
    bl.start(d, SESS)
    check(bl._running() == 1, "a new transcode starts after the stops")
    # the output cap: the session's segments past CAP_BYTES stop it
    bl.CAP_BYTES = 100
    wait_for(lambda: os.path.exists(os.path.join(bl._dir(d), "1.ts")), 10)
    bl.sweep()
    check(state(d) == "capped", "a transcode past the output cap stops (capped)", state(d))
    bl.CAP_BYTES = 300 * 1024 * 1024

    # 5. done: an encoder that ends by itself gives ENDLIST and state done (the playlist answers 200)
    e = new_sid(fake_argv(2))
    bl.start(e, SESS)
    wait_for(lambda: state(e) == "done", 30)
    check(state(e) == "done", "a transcode that ends is done", state(e))
    st, head, body = serve(e, "index.m3u8")
    check(st == 200 and b"#EXT-X-ENDLIST" in body, "a done playlist answers 200 with ENDLIST", "HTTP %d" % st)
    st, head, body = serve(e, "99.ts")
    check(st == 404, "a segment that does not exist after the end is 404", "HTTP %d" % st)

    # 6. a failed encoder (no playlist, process gone) is 'failed', and the playlist answers 410
    f = new_sid([sys.executable, "-c", "import sys; sys.exit(3)"])
    bl.start(f, SESS)
    wait_for(lambda: state(f) != "running", 20)
    check(state(f) == "failed", "an encoder that exits without a playlist is failed", state(f))
    st, head, body = serve(f, "index.m3u8")
    check(st == 410, "a failed transcode answers 410", "HTTP %d" % st)

    # 7. the purge: the session goes, its transcode goes with it
    g = new_sid(fake_argv(60))
    bl.start(g, SESS)
    jpath = hls._path(g, ".json")
    os.remove(jpath)
    bl.purge()
    check(not os.path.isdir(bl._dir(g)), "purge removes the transcode of a session that is gone")
    check(bl._running() == 0 or all(state(x) != "running" for x in bl._sids()), "purge stops the process")

    # 8. Range parsing
    check(bl._parse_range("bytes=0-99", 1000) == (0, 99), "range 0-99")
    check(bl._parse_range("bytes=500-", 1000) == (500, 999), "range from 500 to the end")
    check(bl._parse_range("bytes=-10", 1000) == (990, 999), "suffix range")
    check(bl._parse_range("bytes=900-2000", 1000) == (900, 999), "a range past the end is cut")
    check(bl._parse_range("bytes=2000-3000", 1000) is False, "a range past the size is not satisfiable")
    check(bl._parse_range("items=0-1", 1000) is None, "another unit is ignored")
    check(bl._parse_range("", 1000) is None, "no range")

    # 9. the encoder command: 480x270, Baseline, AAC-LC, 6 s segments, 2 s keyframes, no independent-segments flag
    src = {"video": "https://v", "fps": 25.0, "audio": "https://a", "ua": "UA x", "height": 360}
    argv = REAL_ENCODER("/ff", src)
    joined = " ".join(argv)
    check("-profile:v baseline" in joined and "-level 3.0" in joined and "480:270" in joined, "H.264 Baseline 3.0 at 480x270")
    check("keyint=50:min-keyint=50" in joined, "a keyframe every 2 s (50 frames at 25 fps)")
    check("-hls_time 6" in joined and "-hls_playlist_type event" in joined and "independent_segments" not in joined,
          "6 s event segments (no version-6 flag)")
    check("-f mpegts -i pipe:0" in joined and "-map 0:a:0" in joined, "the encoder reads one MPEG-TS from stdin")
    fa = " ".join(REAL_FETCH("/ff", src))
    check("-c copy -f mpegts pipe:1" in fa and "-map 1:a:0" in fa and "-user_agent UA x" in fa,
          "the fetch copies both streams into one TS on stdout, with the session's user agent")
    check("https://v" in fa and "https://a" in fa, "the fetch reads the video and the audio")
    check(not any(a.startswith("-profile") for a in REAL_FETCH("/ff", dict(src, audio=None))) and
          "-map 1:a:0" not in " ".join(REAL_FETCH("/ff", dict(src, audio=None))),
          "a video without audio is fetched without an audio map")
    check("-c:a aac -profile:a aac_low" in joined and "-b:a 96k" in joined, "AAC-LC 96 kbps")
    src2 = dict(src, fps=60.0)
    check("-r 30" in " ".join(REAL_ENCODER("/ff", src2)), "more than 30 fps is cut to 30")

    shutil.rmtree(TMP, ignore_errors=True)
    print("RESULT: %d check(s) failed" % len(FAILS))
    for f_ in FAILS:
        print("  failed: %s" % f_)
    return len(FAILS)


if __name__ == "__main__":
    sys.exit(main())
