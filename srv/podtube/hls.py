"""The media relay.

YouTube hands out stream URLs that only work from the IP address that asked for them, and the media servers send no
CORS headers.  So the browser cannot fetch them itself: this module relays the HLS manifests and segments.

A *session* is created when a video is resolved (`play`).  Its random id is the only credential the media requests carry
(a browser's <video> element cannot send headers), it names a few files in the cache directory and expires with the
stream URLs.  Nothing under a session id can reach anything but what the server itself put there: the PWA never names an
upstream URL.

  <sid>.json              the session (video, user agent of the client that resolved it, upstream manifest URL, captions)
  <sid>.master            upstream master playlist (fetched lazily, kept for a few minutes)
  <sid>.<stream>.m3u8     the last upstream media playlist of a stream  (v<k> = k-th video variant, a<j> = j-th audio rendition)

Served (PATH_INFO under api.cgi):
  /hls/<sid>/master.m3u8?maxh=720&audio=original   master playlist, H.264+AAC only, capped and with one audio track
  /hls/<sid>/v/<k>.m3u8   /hls/<sid>/a/<j>.m3u8     media playlists, segment URIs rewritten
  /hls/<sid>/s/<stream>/<seq>.ts|.aac                 one segment (streamed)
  /hls/<sid>/prog                                     progressive MP4 (fallback when there is no HLS)
"""
import json
import os
import warnings
warnings.filterwarnings("ignore", category=DeprecationWarning)
try:
    import audioop as _audioop
except Exception:  # Python >= 3.13 removed audioop
    _audioop = None
import re
import secrets
import shutil
import subprocess
import time

from . import config
from .innertube import profile
from .util import HttpError, open_stream, request

SID_RE = re.compile(r"^[A-Za-z0-9_-]{16,48}$")
MASTER_TTL = 600
# swscale flags for every conversion the relay runs (stream_av, stream_mjpeg). The ffmpeg on the Sakura host (6.1.1,
# FreeBSD clang 11) corrupts the default yuv420p -> yuvj420p conversion: frames come out green with magenta stripes.
# accurate_rnd takes another code path that decodes correctly on that build.
SWS_FLAGS = "bicubic+accurate_rnd"


# ---------------------------------------------------------------------------------------------------------------------
# sessions
# ---------------------------------------------------------------------------------------------------------------------

def _path(sid, suffix):
    return os.path.join(config.SESS, sid + suffix)


def _write(path, data):
    tmp = path + ".%d.tmp" % os.getpid()
    with open(tmp, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("utf-8"))
    os.replace(tmp, path)


def new_session(info):
    """`info` is the server-side result of yt.playback (with the stream URLs). Returns the session id."""
    purge()
    sid = secrets.token_urlsafe(16)
    data = {
        "v": info["videoId"],
        "created": int(time.time()),
        "client": info.get("client", "visionos"),
        "ua": profile(info.get("client", "visionos"))["ua"],
        "hls": info.get("hlsURL"),
        "prog": info.get("progressiveURL"),
        "video": info.get("videoURL"),
        "captions": [{"url": c["url"], "languageCode": c["languageCode"], "name": c["name"], "isAuto": c["isAuto"]}
                     for c in info.get("captions", [])],
        "audioTracks": info.get("audioTracks", []),
        "duration": info.get("duration", 0),
        "live": bool(info.get("isLive")),
    }
    _write(_path(sid, ".json"), json.dumps(data))
    return sid


def load(sid):
    """The session, or None when it does not exist (any more)."""
    if not sid or not SID_RE.match(sid):
        return None
    try:
        with open(_path(sid, ".json"), "r", encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        return None
    if time.time() - data.get("created", 0) > (config.get("session_ttl") or 8 * 3600):
        return None
    return data


def purge():
    """Deletes expired sessions (at most once a minute)."""
    stamp = os.path.join(config.SESS, ".purged")
    now = time.time()
    try:
        if now - os.path.getmtime(stamp) < 60:
            return
    except OSError:
        pass
    try:
        with open(stamp, "w") as f:
            f.write(str(int(now)))
    except OSError:
        return
    ttl = (config.get("session_ttl") or 8 * 3600) + 1800
    try:
        for name in os.listdir(config.SESS):
            p = os.path.join(config.SESS, name)
            try:
                if name != ".purged" and now - os.path.getmtime(p) > ttl:
                    os.remove(p)
            except OSError:
                pass
    except OSError:
        pass
    try:                                    # the baseline transcodes (cache/bl/<sid>) go with their sessions
        from . import bl
        bl.purge()
    except Exception:
        pass


# ---------------------------------------------------------------------------------------------------------------------
# m3u8 helpers
# ---------------------------------------------------------------------------------------------------------------------

_ATTR = re.compile(r'([A-Z0-9-]+)=("[^"]*"|[^,]*)')


def parse_attrs(s):
    return [(m.group(1), m.group(2)) for m in _ATTR.finditer(s)]


def attr(attrs, name):
    for k, v in attrs:
        if k == name:
            return v[1:-1] if v.startswith('"') and v.endswith('"') else v
    return None


def build_attrs(attrs):
    return ",".join("%s=%s" % (k, v) for k, v in attrs)


def _upstream(sess, url):
    status, headers, body = request(url, headers={"User-Agent": sess["ua"]}, timeout=30)
    return body.decode("utf-8", "replace")


def upstream_master(sess, sid):
    """Parsed upstream master: {"audio": [(attrs, uri)...], "variants": [(attrs, uri)...], "head": [lines]}."""
    path = _path(sid, ".master")
    text = None
    try:
        if time.time() - os.path.getmtime(path) < MASTER_TTL:
            with open(path, "r", encoding="utf-8") as f:
                text = f.read()
    except OSError:
        pass
    if text is None:
        if not sess.get("hls"):
            raise HttpError(404)
        text = _upstream(sess, sess["hls"])
        try:
            _write(path, text)
        except OSError:
            pass
    audio, variants, head = [], [], []
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        l = lines[i].strip()
        if l.startswith("#EXT-X-MEDIA:"):
            a = parse_attrs(l[len("#EXT-X-MEDIA:"):])
            if attr(a, "TYPE") == "AUDIO":
                audio.append((a, attr(a, "URI")))
        elif l.startswith("#EXT-X-STREAM-INF:"):
            a = parse_attrs(l[len("#EXT-X-STREAM-INF:"):])
            uri = lines[i + 1].strip() if i + 1 < len(lines) else ""
            variants.append((a, uri))
            i += 1
        elif l.startswith("#EXT") and l not in ("#EXTM3U",) and not l.startswith("#EXT-X-MEDIA") and not l.startswith("#EXT-X-STREAM-INF"):
            head.append(l)
        i += 1
    return {"audio": audio, "variants": variants, "head": head}


def variant_height(attrs):
    res = attr(attrs, "RESOLUTION") or ""
    m = re.match(r"(\d+)x(\d+)", res)
    return min(int(m.group(1)), int(m.group(2))) if m else 0         # a portrait 720x1280 is "720p" too


def _primary(tag):
    return (tag or "").lower().split("-")[0].split(".")[0]


def choose_audio(tracks, pref, hl):
    """Which audio track plays: `pref` is "" (automatic: the viewer's language, else the original), "original" or a
    language tag ("ja", "en-us"). Returns the track id, or None when the video has a single track. The PWA applies the
    same rules to show the check mark (web/js/player.js, chooseAudio)."""
    if len(tracks) < 2:
        return None
    original = None
    for t in tracks:
        if t.get("isDefault"):
            original = t
            break
    if original is None:
        original = tracks[0]
    pref = (pref or "").lower()
    if pref == "original":
        return original["id"]
    if pref:
        exact = [t for t in tracks if t["id"].split(".")[0].lower() == pref]
        if exact:
            return exact[0]["id"]
        same = [t for t in tracks if _primary(t["id"]) == _primary(pref)]
        if len(same) == 1:
            return same[0]["id"]
    mine = [t for t in tracks if _primary(t["id"]) == _primary(hl)]
    if mine:
        for t in mine:
            if t.get("isDefault"):
                return t["id"]
        return mine[0]["id"]
    return original["id"]


def build_master(sess, sid, base, maxh=0, audio_pref="", hl="ja"):
    """The master playlist for the browser: H.264 + AAC only (Safari 12 cannot decode VP9), the variants no taller than
    `maxh`, one audio rendition per group, no subtitle renditions (the PWA draws captions itself), URIs pointing at us."""
    up = upstream_master(sess, sid)
    variants = list(enumerate(up["variants"]))
    avc = [(k, v) for k, v in variants if "avc1" in (attr(v[0], "CODECS") or "")]
    if avc:
        variants = avc
    if maxh and maxh > 0:
        capped = [(k, v) for k, v in variants if 0 < variant_height(v[0]) <= maxh]
        if not capped and variants:
            lowest = min(variants, key=lambda kv: variant_height(kv[1][0]) or 99999)
            capped = [lowest]
        variants = capped
    variants.sort(key=lambda kv: int(attr(kv[1][0], "BANDWIDTH") or 0))

    # audio: the renditions of every group that is still used; the chosen track only
    used_groups = []
    for k, (a, uri) in variants:
        g = attr(a, "AUDIO")
        if g and g not in used_groups:
            used_groups.append(g)
    track_id = choose_audio(sess.get("audioTracks") or [], audio_pref, hl)
    chosen = {}
    for j, (a, uri) in enumerate(up["audio"]):
        g = attr(a, "GROUP-ID")
        if g not in used_groups:
            continue
        content_id = attr(a, "YT-EXT-AUDIO-CONTENT-ID")
        score = 0
        if track_id and content_id == track_id:
            score = 3
        elif not track_id and (attr(a, "DEFAULT") or "").upper() == "YES":
            score = 2
        elif g not in chosen:
            score = 1
        if g not in chosen or score > chosen[g][0]:
            chosen[g] = (score, j, a)

    out = ["#EXTM3U", "#EXT-X-INDEPENDENT-SEGMENTS"]
    for g in used_groups:
        if g not in chosen:
            continue
        _, j, a = chosen[g]
        attrs = [("TYPE", "AUDIO"), ("GROUP-ID", '"%s"' % g), ("NAME", '"%s"' % (attr(a, "NAME") or "Default").replace('"', "'"))]
        lang = attr(a, "LANGUAGE")
        if lang:
            attrs.append(("LANGUAGE", '"%s"' % lang))
        attrs += [("DEFAULT", "YES"), ("AUTOSELECT", "YES"), ("URI", '"%s/a/%d.m3u8"' % (base, j))]
        out.append("#EXT-X-MEDIA:" + build_attrs(attrs))
    for k, (a, uri) in variants:
        keep = [(n, v) for n, v in a if n in ("BANDWIDTH", "AVERAGE-BANDWIDTH", "CODECS", "RESOLUTION", "FRAME-RATE", "AUDIO")]
        if attr(a, "AUDIO") not in chosen and any(n == "AUDIO" for n, _ in keep):
            keep = [(n, v) for n, v in keep if n != "AUDIO"]
        out.append("#EXT-X-STREAM-INF:" + build_attrs(keep))
        out.append("%s/v/%d.m3u8" % (base, k))
    return "\n".join(out) + "\n"


def upstream_media(sess, sid, stream):
    """Fetches (and stores) the upstream media playlist of `stream` ("v3", "a0"); returns its text."""
    up = upstream_master(sess, sid)
    kind, idx = stream[0], stream[1:]
    if kind not in ("v", "a") or not idx.isdigit():
        raise HttpError(404)
    idx = int(idx)
    lst = up["variants"] if kind == "v" else up["audio"]
    if idx >= len(lst) or not lst[idx][1]:
        raise HttpError(404)
    text = _upstream(sess, lst[idx][1])
    try:
        _write(_path(sid, ".%s.m3u8" % stream), text)
    except OSError:
        pass
    return text


def rewrite_media(text, base, stream):
    """Segment URIs -> /hls/<sid>/s/<stream>/<seq>.ts (seq = media sequence + position, stable for live playlists)."""
    lines = text.splitlines()
    seq = 0
    for l in lines:
        if l.startswith("#EXT-X-MEDIA-SEQUENCE:"):
            try:
                seq = int(l.split(":", 1)[1].strip())
            except ValueError:
                pass
            break
    out = []
    n = 0
    for l in lines:
        s = l.strip()
        if not s:
            continue
        if s.startswith("#"):
            if s.startswith("#EXT-X-MAP:"):
                a = parse_attrs(s[len("#EXT-X-MAP:"):])
                rest = [(k, v) for k, v in a if k != "URI"]
                rest.append(("URI", '"%s/s/%s/map"' % (base, stream)))
                s = "#EXT-X-MAP:" + build_attrs(rest)
            out.append(s)
        else:
            out.append("%s/s/%s/%d.%s" % (base, stream, seq + n, "aac" if stream.startswith("a") else "ts"))
            n += 1
    return "\n".join(out) + "\n"


def segment_url(sess, sid, stream, seq):
    """The upstream URL of segment `seq` of `stream` (or "map" for the init segment), from the stored playlist."""
    path = _path(sid, ".%s.m3u8" % stream)
    try:
        with open(path, "r", encoding="utf-8") as f:
            text = f.read()
    except OSError:
        text = upstream_media(sess, sid, stream)
    lines = [l.strip() for l in text.splitlines() if l.strip()]
    if seq == "map":
        for l in lines:
            if l.startswith("#EXT-X-MAP:"):
                return attr(parse_attrs(l[len("#EXT-X-MAP:"):]), "URI")
        raise HttpError(404)
    first = 0
    for l in lines:
        if l.startswith("#EXT-X-MEDIA-SEQUENCE:"):
            try:
                first = int(l.split(":", 1)[1].strip())
            except ValueError:
                pass
            break
    idx = int(seq) - first
    uris = [l for l in lines if not l.startswith("#")]
    if idx < 0 or idx >= len(uris):
        # a live playlist that moved on: look again
        text = upstream_media(sess, sid, stream)
        lines = [l.strip() for l in text.splitlines() if l.strip()]
        first = 0
        for l in lines:
            if l.startswith("#EXT-X-MEDIA-SEQUENCE:"):
                try:
                    first = int(l.split(":", 1)[1].strip())
                except ValueError:
                    pass
                break
        uris = [l for l in lines if not l.startswith("#")]
        idx = int(seq) - first
        if idx < 0 or idx >= len(uris):
            raise HttpError(404)
    return uris[idx]


# ---------------------------------------------------------------------------------------------------------------------
# streaming
# ---------------------------------------------------------------------------------------------------------------------

def stream_to(out, url, ua, range_header=None, ctype="video/mp2t", cache="private, max-age=3600", head_only=False):
    """Copies an upstream response to the CGI output as it arrives. Returns the HTTP status that was sent."""
    headers = {"User-Agent": ua}
    if range_header:
            headers["Range"] = range_header
    try:
            r = open_stream(url, headers)
    except HttpError as e:
            status = 410 if e.status in (403, 410) else 502
            body = b'{"error":{"code":"upstream","message":"upstream HTTP %d","status":%d}}' % (e.status, status)
            out.write(b"Status: %d\r\nContent-Type: application/json\r\nCache-Control: no-store\r\nContent-Length: %d\r\n\r\n" % (status, len(body)))
            out.write(body)
            return status
    except OSError:
            body = b'{"error":{"code":"upstream","message":"upstream unreachable","status":502}}'
            out.write(b"Status: 502\r\nContent-Type: application/json\r\nCache-Control: no-store\r\nContent-Length: %d\r\n\r\n" % len(body))
            out.write(body)
            return 502
    status = r.status
    lines = ["Status: %d" % status, "Content-Type: %s" % ctype, "Cache-Control: %s" % cache,
                 "Accept-Ranges: bytes"]
    cl = r.headers.get("Content-Length")
    if cl:
            lines.append("Content-Length: %s" % cl)
    cr = r.headers.get("Content-Range")
    if cr:
            lines.append("Content-Range: %s" % cr)
    out.write(("\r\n".join(lines) + "\r\n\r\n").encode("ascii"))
    if head_only:
            r.close()
            return status
    try:
            while True:
                chunk = r.read(65536)
                if not chunk:
                    break
                out.write(chunk)
    except (BrokenPipeError, ConnectionError):
            pass
    except OSError:
            pass
    finally:
            try:
                r.close()
            except Exception:
                pass
    return status


def stream_mjpeg(out, sess, sid=None, width=466, height=466, fps=5, head_only=False):
    """Transcode the session's HLS stream to a bounded MJPEG stream for small clients."""
    ffmpeg = shutil.which("ffmpeg") or os.path.expanduser("~/.local/bin/ffmpeg")
    convert = shutil.which("convert")
    source = sess.get("video") or sess.get("prog") or sess.get("hls")
    if sid and sess.get("hls") and not (sess.get("video") or sess.get("prog")):
        try:
            variants = upstream_master(sess, sid)["variants"]
            avc = [uri for attrs, uri in variants if "avc1" in (attr(attrs, "CODECS") or "") and uri]
            if avc:
                source = avc[0]
        except (OSError, HttpError, ValueError):
            pass
    if not ffmpeg or not source:
            return False
    try:
            width = max(96, min(int(width), 466))
            height = max(96, min(int(height), 466))
            fps = max(1, min(int(fps), 10))
    except (TypeError, ValueError):
            return False
    # every conversion takes SWS_FLAGS, and the final format is explicit: yuvj420p for the mjpeg encoder, rgb24 for PNG
    vf = "scale=%d:%d:force_original_aspect_ratio=decrease:flags=%s,pad=%d:%d:(ow-iw)/2:(oh-ih)/2,fps=%d,format=%s" % (
            width, height, SWS_FLAGS, width, height, fps, "rgb24" if convert else "yuvj420p")
    args = [
            ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-threads", "1", "-sws_flags", SWS_FLAGS,
            "-user_agent", sess["ua"], "-i", source,
            "-an", "-vf", vf,
    ]
    if convert:
            args += ["-f", "image2pipe", "-vcodec", "png", "pipe:1"]
    else:
            args += ["-c:v", "mjpeg", "-threads", "1", "-pix_fmt", "yuvj420p",
                     "-q:v", "7", "-f", "mjpeg", "pipe:1"]
    if head_only:
            out.write(("Status: 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                       "Cache-Control: no-store\r\n\r\n").encode("ascii"))
            return True
    out.write(("Status: 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                   "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n").encode("ascii"))
    proc = None
    try:
            proc = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
            buf = bytearray()
            while True:
                chunk = proc.stdout.read(16384)
                if not chunk:
                    break
                buf.extend(chunk)
                if convert:
                    while True:
                        end = buf.find(b"\x00\x00\x00\x00IEND\xaeB\x60\x82")
                        if end < 0:
                            break
                        end += 12
                        png = bytes(buf[:end])
                        del buf[:end]
                        try:
                            encoded = subprocess.check_output(
                                [convert, "png:-", "-strip", "-quality", "75", "jpeg:-"],
                                input=png, stderr=subprocess.DEVNULL)
                        except (OSError, subprocess.CalledProcessError):
                            return False
                        out.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n" % len(encoded))
                        out.write(encoded)
                        out.write(b"\r\n")
                        out.flush()
                    continue
                while True:
                    start = buf.find(b"\xff\xd8")
                    if start < 0:
                        if len(buf) > 2:
                            del buf[:-2]
                        break
                    end = buf.find(b"\xff\xd9", start + 2)
                    if end < 0:
                        if start:
                            del buf[:start]
                        break
                    frame = bytes(buf[start:end + 2])
                    del buf[:end + 2]
                    out.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n" % len(frame))
                    out.write(frame)
                    out.write(b"\r\n")
                    out.flush()
    except (BrokenPipeError, ConnectionError, OSError):
            pass
    finally:
            if proc is not None:
                try:
                    proc.kill()
                except OSError:
                    pass
                try:
                    proc.wait(timeout=2)
                except (OSError, subprocess.TimeoutExpired):
                    pass
    return True


# ---------------------------------------------------------------------------------------------------------------------
# PTAV stream (T-Deck A/V)
# ---------------------------------------------------------------------------------------------------------------------

import select
import struct
import tempfile
import urllib.parse


def ffmpeg_path():
    p = shutil.which("ffmpeg") or os.path.expanduser("~/.local/bin/ffmpeg")
    return p if (p and os.path.exists(p)) else None


def parse_av_params(q):
    try:
        t = float(q.get("t", 0))
    except (TypeError, ValueError):
        raise ValueError("bad t")
    if t < 0:
        raise ValueError("bad t")
    try:
        w = int(q.get("w", 320))
        h = int(q.get("h", 180))
        fps = int(q.get("fps", 10))
        qv = int(q.get("q", 8))
        rate = int(q.get("rate", 22050))
        video = int(q.get("video", 1))
        audio = int(q.get("audio", 1))
        acodec = str(q.get("acodec", "pcm")).lower()
    except (TypeError, ValueError):
        raise ValueError("bad params")
    if not (1 <= w <= 480):
        raise ValueError("bad w")
    if not (1 <= h <= 360):
        raise ValueError("bad h")
    if not (1 <= fps <= 30):
        raise ValueError("bad fps")
    if not (2 <= qv <= 31):
        raise ValueError("bad q")
    if rate not in (8000, 11025, 16000, 22050, 32000, 44100):
        raise ValueError("bad rate")
    if video not in (0, 1) or audio not in (0, 1):
        raise ValueError("bad video/audio")
    if video == 0 and audio == 0:
        raise ValueError("no streams")
    if acodec not in ("pcm", "adpcm"):
        raise ValueError("bad acodec")
    return {"t": t, "w": w, "h": h, "fps": fps, "q": qv, "rate": rate, "video": video, "audio": audio, "acodec": acodec}


def _fmt_secs(t):
    s = "%.3f" % t
    s = s.rstrip("0").rstrip(".")
    return s if s else "0"


def _av_sources(sess, sid, params):
    video = params["video"] == 1
    audio = params["audio"] == 1
    h = params["h"]
    vurl = None
    aurl = None
    vgroup = None
    if sess.get("hls"):
        try:
            up = upstream_master(sess, sid)
        except Exception:
            up = None
        if up:
            if video:
                avc = [(a, u) for (a, u) in up["variants"] if "avc1" in (attr(a, "CODECS") or "") and u]
                if avc:
                    cands = [x for x in avc if variant_height(x[0]) >= h]
                    if cands:
                        choice = min(cands, key=lambda x: int(attr(x[0], "BANDWIDTH") or 0))
                    else:
                        choice = max(avc, key=lambda x: (variant_height(x[0]), int(attr(x[0], "BANDWIDTH") or 0)))
                    vurl = choice[1]
                    vgroup = attr(choice[0], "AUDIO")
            if audio:
                pool = up["audio"]
                if video and vgroup:
                    gpool = [x for x in pool if attr(x[0], "GROUP-ID") == vgroup]
                    if gpool:
                        pool = gpool
                track_id = choose_audio(sess.get("audioTracks") or [], "", "ja")
                chosen = None
                best = -1
                for (a, u) in pool:
                    if not u:
                        continue
                    content_id = attr(a, "YT-EXT-AUDIO-CONTENT-ID")
                    score = 0
                    if track_id and content_id == track_id:
                        score = 3
                    elif not track_id and (attr(a, "DEFAULT") or "").upper() == "YES":
                        score = 2
                    else:
                        score = 1
                    if score > best:
                        best = score
                        chosen = (a, u)
                if chosen is not None:
                    aurl = chosen[1]
    base = sess.get("hls")
    if video and not vurl:
        vurl = sess.get("video") or sess.get("prog") or sess.get("hls")
    if audio and not aurl:
        aurl = sess.get("prog") or sess.get("video") or sess.get("hls")
    if vurl and not (str(vurl).startswith("http://") or str(vurl).startswith("https://")):
        vurl = urllib.parse.urljoin(base, vurl) if base else vurl
    if aurl and not (str(aurl).startswith("http://") or str(aurl).startswith("https://")):
        aurl = urllib.parse.urljoin(base, aurl) if base else aurl
    return vurl, aurl


def stream_av(out, sess, sid, params, head_only=False):
    video = params["video"] == 1
    audio = params["audio"] == 1
    acodec = params.get("acodec", "pcm")
    use_adpcm = (acodec == "adpcm" and _audioop is not None)
    adpcm_state = (0, 0)
    t = params["t"]
    w = params["w"]
    h = params["h"]
    fps = params["fps"]
    q = params["q"]
    rate = params["rate"]

    ffmpeg = ffmpeg_path()
    if not ffmpeg:
        return False
    vurl, aurl = _av_sources(sess, sid, params)
    if video and not vurl:
        return False
    if audio and not aurl:
        return False

    posix = (os.name == "posix")
    tmp_audio = None
    if posix:
        vr, vw = os.pipe()
        if audio:
            ar, aw = os.pipe()
        else:
            ar, aw = None, None
    else:
        vr, vw = None, None
        ar, aw = None, None
        # Windows fallback: stdout for the first enabled stream, temp file for the second
        if video and audio:
            tmp_audio = tempfile.mktemp(prefix="ptav_")
            try:
                open(tmp_audio, "wb").close()
            except OSError:
                pass
        # targets resolved below

    seeking = t > 0.5
    pre = min(t, 6.5) if (seeking and video) else 0.0
    if not video:
        pre = 0.0
        seeking = t > 0.5
    # if no video but seeking, audio still seeks
    ua = sess["ua"]
    argv = [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-nostats", "-y", "-probesize", "32", "-analyzeduration", "0", "-flush_packets", "1", "-threads", "1", "-sws_flags", SWS_FLAGS]

    video_map = None
    audio_map = None
    if video:
        if str(vurl).startswith("http"):
            argv += ["-user_agent", ua]
        if seeking:
            argv += ["-seek_timestamp", "1", "-thread_queue_size", "64"]
            if t - pre > 0.01:
                argv += ["-ss", _fmt_secs(t - pre)]
            if pre > 0:
                argv += ["-itsoffset", "-" + _fmt_secs(pre)]
        else:
            argv += ["-seek_timestamp", "1", "-thread_queue_size", "64"]
        argv += ["-c:v", "h264", "-threads", "1", "-i", vurl]
        video_map = "0:v:0"
    if audio:
        if str(aurl).startswith("http"):
            argv += ["-user_agent", ua]
        argv += ["-seek_timestamp", "1", "-thread_queue_size", "64"]
        if seeking:
            argv += ["-ss", _fmt_secs(t)]
        argv += ["-i", aurl]
        audio_map = ("1:a:0" if video else "0:a:0")

    # filters
    vf = []
    if video:
        if seeking and pre > 0:
            vf.append("trim=start=0")
        else:
            vf.append("setpts='PTS-if(gt(STARTPTS*TB,3.0),STARTPTS,0)'")
        vf.append("scale=%d:%d:force_original_aspect_ratio=decrease:flags=%s" % (w, h, SWS_FLAGS))
        vf.append("pad=%d:%d:(ow-iw)/2:(oh-ih)/2" % (w, h))
        vf.append("fps=fps=%d:start_time=0" % fps)
        vf.append("format=yuvj420p")   # explicit final format, the same as -pix_fmt below
    af = []
    if audio:
        if not (seeking and pre > 0):
            af.append("asetpts='PTS-if(gt(STARTPTS*TB,3.0),STARTPTS,0)'")
        af.append("aresample=async=1:first_pts=0")

    if posix:
        v_target = "pipe:%d" % vw
        a_target = ("pipe:%d" % aw) if (audio and aw is not None) else None
        pass_fds = [vw]
        if audio and aw is not None:
            pass_fds.append(aw)
    else:
        pass_fds = ()
        if video and audio:
            v_target = "pipe:1"
            a_target = tmp_audio
        elif video:
            v_target = "pipe:1"
            a_target = None
        else:
            v_target = None
            a_target = "pipe:1"
    if video:
        argv += ["-map", video_map, "-an", "-sn", "-pix_fmt", "yuvj420p"]
        if vf:
            argv += ["-vf", ",".join(vf)]
        argv += ["-r", str(fps), "-q:v", str(q), "-threads", "1", "-f", "image2pipe", "-c:v", "mjpeg", v_target]
    if audio:
        argv += ["-map", audio_map, "-vn", "-sn", "-ac", "1", "-ar", str(rate)]
        if af:
            argv += ["-af", ",".join(af)]
        argv += ["-threads", "1", "-f", "s16le", a_target]

    # write HTTP header
    out.write(b"Status: 200 OK\r\nContent-Type: application/x-podtube-av\r\nCache-Control: no-store\r\n\r\n")
    out.flush()
    if head_only:
        if posix:
            for fd in (vw, aw):
                if fd is not None:
                    try:
                        os.close(fd)
                    except OSError:
                        pass
        return True

    proc = None
    win_stdout = (subprocess.PIPE if (not posix and ("pipe:1" in (v_target, a_target))) else subprocess.DEVNULL)
    try:
        proc = subprocess.Popen(argv, stdout=win_stdout, stderr=subprocess.DEVNULL,
                                pass_fds=pass_fds, bufsize=0)
    except Exception:
        if posix:
            for fd in (vw, aw, vr, ar):
                if fd is not None:
                    try:
                        os.close(fd)
                    except OSError:
                        pass
        return False

    # close write ends in parent (posix)
    if posix:
        try:
            os.close(vw)
        except OSError:
            pass
        vw = None
        if audio:
            try:
                os.close(aw)
            except OSError:
                pass
            aw = None
    else:
        # set read fds from stdout / temp file
        if video and audio:
            vr = proc.stdout.fileno()
            for _ in range(100):
                if os.path.exists(tmp_audio):
                    break
                time.sleep(0.05)
            ar = os.open(tmp_audio, os.O_RDONLY | getattr(os, "O_BINARY", 0))
        elif video:
            vr = proc.stdout.fileno()
        else:
            ar = proc.stdout.fileno()

    flags = (1 if video else 0) | (2 if audio else 0)
    if audio and use_adpcm:
        flags |= 0x04
    dur_ms = int((sess.get("duration") or 0) * 1000)
    start_ms = int(t * 1000)
    out.write(struct.pack("<4sBBHHBBIII", b"PTAV", 1, flags, w, h, fps, 1, rate, start_ms, dur_ms))
    out.flush()

    vbuf = bytearray()
    abuf = bytearray()
    vframes = 0
    asamples = 0
    block_samples = max(2, (int(rate * 0.1) // 2) * 2)
    block_bytes = block_samples * 2

    vqueue = []
    aqueue = []
    video_eof = (not video)
    audio_eof = (not audio)
    last_pts = None
    vr_closed = False
    ar_closed = False

    def try_flush():
        nonlocal last_pts
        while True:
            v0 = vqueue[0] if vqueue else None
            a0 = aqueue[0] if aqueue else None
            pick = None
            if v0 and a0:
                if v0[0] <= a0[0]:
                    pick = vqueue.pop(0)
                else:
                    pick = aqueue.pop(0)
            elif v0 and (audio_eof or not audio):
                pick = vqueue.pop(0)
            elif a0 and (video_eof or not video):
                pick = aqueue.pop(0)
            else:
                break
            pts = pick[0]
            typ = pick[1]
            payload = pick[2]
            if last_pts is not None and pts < last_pts:
                pts = last_pts
            out.write(struct.pack("<B3sII", ord(typ), b"\\x00\\x00\\x00", pts, len(payload)))
            if payload:
                out.write(payload)
            out.flush()
            last_pts = pts

    disconnected = False
    try:
        if not posix:
            if vr is not None:
                try:
                    os.set_blocking(vr, False)
                except (OSError, ValueError):
                    pass
        while not (video_eof and audio_eof and not vqueue and not aqueue):
            if posix:
                readable = []
                if video and not video_eof and vr is not None and not vr_closed:
                    readable.append(vr)
                if audio and not audio_eof and ar is not None and not ar_closed:
                    readable.append(ar)
                if readable:
                    try:
                        rlist, _, _ = select.select(readable, [], [], 0.5)
                    except Exception:
                        rlist = []
                else:
                    rlist = []
                    time.sleep(0.05)
            else:
                rlist = []
                if video and not video_eof and vr is not None and not vr_closed:
                    rlist.append(vr)
                if audio and not audio_eof and ar is not None and not ar_closed:
                    rlist.append(ar)
                # we will poll each fd below; sleep a bit to avoid busy loop
                time.sleep(0.02)
            for fd in rlist:
                try:
                    data = os.read(fd, 65536)
                except BlockingIOError:
                    data = None
                except OSError:
                    data = b""
                if data is None:
                    if fd == vr:
                        pass
                    continue
                if (not posix) and data == b"" and fd == vr:
                    pass
                if not data:
                    if (not posix) and proc.poll() is None and fd == ar and tmp_audio:
                        time.sleep(0.1)
                        continue
                    if fd == vr:
                        video_eof = True
                        vr_closed = True
                    else:
                        audio_eof = True
                        ar_closed = True
                    try:
                        os.close(fd)
                    except OSError:
                        pass
                    if fd == vr:
                        vr = None
                    else:
                        ar = None
                    continue
                if fd == vr:
                    vbuf.extend(data)
                    while True:
                        si = vbuf.find(b"\xff\xd8")
                        if si < 0:
                            if len(vbuf) > 2:
                                del vbuf[:-2]
                            break
                        ei = vbuf.find(b"\xff\xd9", si + 2)
                        if ei < 0:
                            if si > 0:
                                del vbuf[:si]
                            break
                        frame = bytes(vbuf[si:ei + 2])
                        del vbuf[:ei + 2]
                        pts = start_ms + int(vframes * 1000.0 / fps)
                        vqueue.append((pts, "V", frame))
                        vframes += 1
                else:
                    abuf.extend(data)
                    while len(abuf) >= block_bytes:
                        chunk = bytes(abuf[:block_bytes])
                        del abuf[:block_bytes]
                        pts = start_ms + int(asamples * 1000.0 / rate)
                        if use_adpcm:
                            st_before = adpcm_state
                            adpcm_bytes, new_state = _audioop.lin2adpcm(chunk, 2, adpcm_state)
                            adpcm_state = new_state
                            payload = struct.pack("<hBB", st_before[0], st_before[1], 0) + adpcm_bytes
                            aqueue.append((pts, "P", payload))
                        else:
                            aqueue.append((pts, "A", chunk))
                        asamples += block_samples
            try_flush()
            # if proc died and pipes closed, loop condition handles
        try_flush()
        # send E
        epts = last_pts if last_pts is not None else start_ms
        out.write(struct.pack("<B3sII", ord("E"), b"\\x00\\x00\\x00", epts, 0))
        out.flush()
    except (BrokenPipeError, ConnectionError):
        disconnected = True
    except OSError as e:
        # could be broken pipe
        disconnected = True
    except Exception as e:
        try:
            xpts = last_pts if last_pts is not None else start_ms
            msg = json.dumps({"code": "stream", "message": str(e)})
            payload = msg.encode("utf-8")
            out.write(struct.pack("<B3sII", ord("X"), b"\\x00\\x00\\x00", xpts, len(payload)))
            out.write(payload)
            out.flush()
        except Exception:
            pass
    finally:
        if proc is not None:
            try:
                if proc.poll() is None:
                    proc.kill()
            except OSError:
                pass
            try:
                proc.wait(timeout=3)
            except Exception:
                pass
        for fd in (vr, ar):
            if fd is not None:
                try:
                    os.close(fd)
                except OSError:
                    pass
        if (not posix) and tmp_audio:
            try:
                if os.path.exists(tmp_audio):
                    os.remove(tmp_audio)
            except OSError:
                pass
    return True
