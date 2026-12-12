"""The signature and n solver of the video picture (the WEB_EMBEDDED_PLAYER client).

YouTube's web player scrambles two parts of the stream URLs it hands out: the `n` parameter (throttling) and, for some
formats, a signature `s` that goes into the parameter `sp`. The code that does it is in the player's base.js. The phone
cannot run it (no JavaScript engine that fits its 128 MB), so the server runs the bundled solver (ejs/ytsolver.js,
yt-dlp-ejs 0.9.0, the same code as the original iOS app's PodTube/Solver) in node, and the phone builds the URL.

Two routes (api.py), both behind the access key:
  GET  ejs/player?v=<id>   the embed page of the video (the context of the WEB_EMBEDDED_PLAYER request, its
                           encryptedHostFlags, the visitor id), the player's path and its signatureTimestamp
  POST ejs/solve           {"player": <path>, "s": [...], "n": [...]} -> {"s": {in: out}, "n": {in: out}}

Node runs with --jitless. The default V8 reserves about 650 MB of virtual memory, and the shared host ended such
processes within a fraction of a second (measured on the Sakura server, 2026-12-12). With --jitless a first solve for
a new player takes about 4 s and about 200 MB; later solves use the preprocessed player (about 0.2 s, 85 MB).
"""
import json
import os
import re
import shutil
import subprocess
import time

from . import config
from .util import HttpError, request

ORIGIN = "https://www.youtube.com"
# Browser identity of the embed page and of the player request (yt-dlp's web_embedded client). The Accept-Language is
# needed: the player build the page names depends on it, and the solver has to be run with that build.
UA = ("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/15.5 "
      "Safari/605.1.15,gzip(gfe)")
ACCEPT_LANGUAGE = "en-us,en;q=0.5"
# yt-dlp's embedUrl for web_embedded: the embed page is requested with it as the Referer, and the player request names
# it, because the embed context (its encryptedHostFlags and embeddedPlayerEncryptedContext) is issued for that origin.
EMBED_URL = "https://www.reddit.com/"
DISCOVER_ID = "dQw4w9WgXcQ"          # the embed page used to find the current player when no video is given
PLAYER_TTL = 3600
EMBED_TTL = 900
SOLVE_TIMEOUT = 20
MAX_CHALLENGES = 8
KEEP_PLAYERS = 2
MAX_SOLVED = 512
MAX_EMBEDS = 200

_PLAYER_PATH = re.compile(r"^(?!.*\.\.)/s/player/([0-9a-f]{8})/[A-Za-z0-9_.\-]+(?:/[A-Za-z0-9_.\-]+){0,3}/base\.js\Z")
_CHALLENGE = re.compile(r"^[A-Za-z0-9_.\-~=+/,%!*()'\[\]{}|:]{1,300}\Z")
_FLAGS = re.compile(r"^[A-Za-z0-9_\-=%]{0,2000}\Z")
_VIDEO = re.compile(r"^[0-9A-Za-z_-]{11}\Z")
_STS = re.compile(r"(?:signatureTimestamp|sts)\s*:\s*([0-9]{5,8})")
_JSURL = re.compile(r'"jsUrl"\s*:\s*"(\\?/s\\?/player\\?/[0-9a-f]{8}\\?/[^"]{1,300}?base\.js)"')


class EjsError(Exception):
    """kind: "bad" (the request is wrong) | "upstream" (YouTube did not answer as expected) | "solver"."""

    def __init__(self, kind, message):
        Exception.__init__(self, message)
        self.kind = kind
        self.message = message


# ---------------------------------------------------------------------------------------------------------------------
# files (the cache directory: ~/.podtube/cache/ejs, safe to delete)
# ---------------------------------------------------------------------------------------------------------------------

def _dir():
    d = os.path.join(config.CACHE, "ejs")
    try:
        os.makedirs(d, mode=0o700, exist_ok=True)
    except OSError:
        pass
    return d


def _read(path):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return f.read()
    except (OSError, ValueError):
        return None


def _load_json(path):
    text = _read(path)
    if text is None:
        return None
    try:
        data = json.loads(text)
    except ValueError:
        return None
    return data if isinstance(data, dict) else None


def _write(path, text):
    tmp = path + ".%d.tmp" % os.getpid()
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    os.replace(tmp, path)


def _unlink(path):
    try:
        os.remove(path)
    except OSError:
        pass


def _prune(d):
    """Keeps the files of the KEEP_PLAYERS newest players and at most MAX_EMBEDS embed contexts."""
    players = {}
    embeds = []

    def mtime(p):
        try:
            return os.path.getmtime(p)
        except OSError:
            return 0

    for name in os.listdir(d):
        m = re.match(r"^([0-9a-f]{8})\.(js|json|pre|solved\.json)$", name)
        if m:
            if m.group(2) == "js":
                players[m.group(1)] = mtime(os.path.join(d, name))
            else:
                players.setdefault(m.group(1), 0)
        elif re.match(r"^embed-[0-9A-Za-z_-]{11}\.json$", name):
            embeds.append((mtime(os.path.join(d, name)), name))
    keep = set(sorted(players, key=lambda k: players[k], reverse=True)[:KEEP_PLAYERS])
    for name in os.listdir(d):
        m = re.match(r"^([0-9a-f]{8})\.", name)
        if m and m.group(1) not in keep:
            _unlink(os.path.join(d, name))
    embeds.sort(reverse=True)
    for _, name in embeds[MAX_EMBEDS:]:
        _unlink(os.path.join(d, name))


# ---------------------------------------------------------------------------------------------------------------------
# YouTube
# ---------------------------------------------------------------------------------------------------------------------

def _get(url, referer=None, timeout=25):
    h = {"User-Agent": UA, "Accept-Language": ACCEPT_LANGUAGE}
    if referer:
        h["Referer"] = referer
    try:
        _, _, body = request(url, headers=h, timeout=timeout)
    except HttpError as e:
        raise EjsError("upstream", "YouTube answered HTTP %d" % e.status)
    except OSError:
        raise EjsError("upstream", "YouTube is unreachable")
    return body.decode("utf-8", "replace")


def _json_object(text, start):
    """The JSON object whose '{' is text[start] (string-aware brace matching). Raises ValueError."""
    depth, i, in_str, esc, n = 0, start, False, False, len(text)
    while i < n:
        c = text[i]
        if in_str:
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
        elif c == '"':
            in_str = True
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return json.loads(text[start:i + 1])
        i += 1
    raise ValueError("unbalanced")


def _embed(video_id):
    """The embed page of a video, read the way yt-dlp's web_embedded client reads it."""
    page = _get("%s/embed/%s?html5=1" % (ORIGIN, video_id), referer=EMBED_URL)
    i = page.find('"INNERTUBE_CONTEXT"')
    start = page.find("{", i) if i >= 0 else -1
    if start < 0:
        raise EjsError("upstream", "no context in the embed page")
    try:
        ctx = _json_object(page, start)
    except ValueError:
        raise EjsError("upstream", "the embed context is not readable")
    client = ctx.get("client") if isinstance(ctx, dict) else None
    if not isinstance(client, dict) or client.get("clientName") != "WEB_EMBEDDED_PLAYER":
        raise EjsError("upstream", "the embed page has no WEB_EMBEDDED_PLAYER context")
    thirdparty = ctx.get("thirdParty")
    if not isinstance(thirdparty, dict):
        thirdparty = {}
        ctx["thirdParty"] = thirdparty
    thirdparty["embedUrl"] = EMBED_URL
    flags = ""
    j = page.find('"WEB_PLAYER_CONTEXT_CONFIG_ID_EMBEDDED_PLAYER"')
    jstart = page.find("{", j) if j >= 0 else -1
    if jstart >= 0:
        try:
            cfg = _json_object(page, jstart)
            value = cfg.get("encryptedHostFlags") if isinstance(cfg, dict) else None
            if isinstance(value, str) and _FLAGS.match(value):
                flags = value
        except ValueError:
            flags = ""
    m = _JSURL.search(page)
    if not m:
        raise EjsError("upstream", "no player in the embed page")
    path = m.group(1).replace("\\", "")
    if not _PLAYER_PATH.match(path):
        raise EjsError("upstream", "unexpected player path")
    visitor = client.get("visitorData")
    version = client.get("clientVersion")
    if not isinstance(visitor, str) or not visitor or not isinstance(version, str) or not version:
        raise EjsError("upstream", "the embed context is incomplete")
    return {"context": ctx, "flags": flags, "player": path, "visitor": visitor, "clientVersion": version,
            "userAgent": client.get("userAgent") if isinstance(client.get("userAgent"), str) else UA}


def _player(path):
    """(player id, signatureTimestamp). base.js is downloaded once per player and kept (<id>.js, <id>.json)."""
    m = _PLAYER_PATH.match(path)
    if not m:
        raise EjsError("bad", "bad player path")
    pid = m.group(1)
    d = _dir()
    meta = _load_json(os.path.join(d, pid + ".json"))
    if meta and meta.get("path") == path and isinstance(meta.get("sts"), int) and os.path.exists(os.path.join(d, pid + ".js")):
        return pid, meta["sts"]
    js = _get(ORIGIN + path, timeout=40)
    sm = _STS.search(js)
    if not sm:
        raise EjsError("upstream", "no signatureTimestamp in the player")
    sts = int(sm.group(1))
    _unlink(os.path.join(d, pid + ".pre"))      # a preprocessed copy belongs to the file it came from
    _write(os.path.join(d, pid + ".js"), js)
    _write(os.path.join(d, pid + ".json"), json.dumps({"path": path, "sts": sts, "fetched": int(time.time())}))
    _prune(d)
    return pid, sts


# ---------------------------------------------------------------------------------------------------------------------
# the solver
# ---------------------------------------------------------------------------------------------------------------------

def _node():
    """node: config `node_path`, then ~/.local/bin/node (the Sakura host), then the PATH."""
    cands = []
    if config.get("node_path"):
        cands.append(str(config.get("node_path")))
    cands.append(os.path.expanduser("~/.local/bin/node"))
    found = shutil.which("node")
    if found:
        cands.append(found)
    for c in cands:
        if c and os.path.isfile(c) and os.access(c, os.X_OK):
            return c
    return None


def _run_node(payload):
    node = _node()
    if not node:
        raise EjsError("solver", "node is not installed on the server")
    run = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ejs", "run.js")
    argv = [node, "--jitless", "--max-old-space-size=160", "--max-semi-space-size=1", run]
    env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "LANG": "C.UTF-8", "LC_ALL": "C.UTF-8"}
    if os.environ.get("SYSTEMROOT"):
        env["SYSTEMROOT"] = os.environ["SYSTEMROOT"]
    try:
        p = subprocess.run(argv, input=payload.encode("utf-8"), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           env=env, timeout=SOLVE_TIMEOUT)
    except subprocess.TimeoutExpired:
        raise EjsError("solver", "the solver timed out")
    except OSError:
        raise EjsError("solver", "node could not be started")
    try:
        return json.loads(p.stdout.decode("utf-8"))
    except ValueError:
        raise EjsError("solver", "the solver answer is not JSON (exit %d)" % p.returncode)


def _answers(res, reqs):
    if res.get("type") != "result":
        raise EjsError("solver", "solver: %s" % str(res.get("error"))[:200])
    responses = res.get("responses")
    if not isinstance(responses, list) or len(responses) != len(reqs):
        raise EjsError("solver", "solver: missing responses")
    out = {"s": {}, "n": {}}
    for req, r in zip(reqs, responses):
        kind = "n" if req["type"] == "n" else "s"
        if not isinstance(r, dict) or r.get("type") != "result" or not isinstance(r.get("data"), dict):
            raise EjsError("solver", "solver: %s" % str((r or {}).get("error") if isinstance(r, dict) else "bad answer")[:200])
        for challenge, value in r["data"].items():
            if isinstance(value, str):
                out[kind][challenge] = value
        for challenge in req["challenges"]:
            if challenge not in out[kind]:
                raise EjsError("solver", "solver: a %s challenge is unsolved" % kind)
    return out


def _run_solver(pid, reqs):
    """Solves with the preprocessed player when it is kept (fast); otherwise from the player, and keeps that."""
    d = _dir()
    pre = _read(os.path.join(d, pid + ".pre"))
    if pre:
        res = _run_node(json.dumps({"type": "preprocessed", "preprocessed_player": pre, "requests": reqs}))
        if res.get("type") == "result":
            return _answers(res, reqs)
        _unlink(os.path.join(d, pid + ".pre"))       # a copy the solver refuses is dropped
    js = _read(os.path.join(d, pid + ".js"))
    if js is None:
        raise EjsError("upstream", "the player is not cached")
    res = _run_node(json.dumps({"type": "player", "player": js, "requests": reqs, "output_preprocessed": True}))
    if isinstance(res.get("preprocessed_player"), str) and res.get("preprocessed_player"):
        _write(os.path.join(d, pid + ".pre"), res["preprocessed_player"])
    return _answers(res, reqs)


def check_request(player, s_list, n_list):
    """Validates a solve request; returns (path, s, n) with duplicates removed. Raises EjsError("bad")."""
    if not isinstance(player, str) or not _PLAYER_PATH.match(player):
        raise EjsError("bad", "bad player path")
    out = []
    for name, lst in (("s", s_list), ("n", n_list)):
        if not isinstance(lst, list) or len(lst) > MAX_CHALLENGES:
            raise EjsError("bad", "bad %s list" % name)
        clean = []
        for c in lst:
            if not isinstance(c, str) or not _CHALLENGE.match(c):
                raise EjsError("bad", "bad challenge")
            if c not in clean:
                clean.append(c)
        out.append(clean)
    if not out[0] and not out[1]:
        raise EjsError("bad", "no challenges")
    return player, out[0], out[1]


def solve(player, s_list, n_list):
    """{"s": {challenge: answer}, "n": {challenge: answer}} for the player at `player`. Answers are cached per player."""
    player, s_list, n_list = check_request(player, s_list, n_list)
    pid, _ = _player(player)
    d = _dir()
    cache_path = os.path.join(d, pid + ".solved.json")
    cache = _load_json(cache_path) or {}
    out = {"s": {}, "n": {}}
    reqs = []
    missing = {"s": [], "n": []}
    for kind, values in (("s", s_list), ("n", n_list)):
        for v in values:
            hit = cache.get(kind + ":" + v)
            if isinstance(hit, str):
                out[kind][v] = hit
            else:
                missing[kind].append(v)
    if missing["n"]:
        reqs.append({"type": "n", "challenges": missing["n"]})
    if missing["s"]:
        reqs.append({"type": "sig", "challenges": missing["s"]})
    if reqs:
        solved = _run_solver(pid, reqs)
        for kind in ("s", "n"):
            for challenge, answer in solved[kind].items():
                out[kind][challenge] = answer
                cache[kind + ":" + challenge] = answer
        while len(cache) > MAX_SOLVED:
            cache.pop(next(iter(cache)))
        _write(cache_path, json.dumps(cache))
    return out


# ---------------------------------------------------------------------------------------------------------------------
# the routes' answers
# ---------------------------------------------------------------------------------------------------------------------

def player_info():
    """The current player (found on the embed page of DISCOVER_ID), cached for PLAYER_TTL."""
    d = _dir()
    cached = _load_json(os.path.join(d, "player.json"))
    if cached and time.time() - cached.get("fetched", 0) < PLAYER_TTL and isinstance(cached.get("player"), str):
        return cached
    emb = _embed(DISCOVER_ID)
    _, sts = _player(emb["player"])
    out = {"player": emb["player"], "sts": sts, "fetched": int(time.time()), "client_version": emb["clientVersion"]}
    _write(os.path.join(d, "player.json"), json.dumps(out))
    return out


def player_for_video(video_id):
    """The player and sts of the embed page of one video, with the context of its WEB_EMBEDDED_PLAYER request."""
    if not _VIDEO.match(video_id or ""):
        raise EjsError("bad", "bad video id")
    d = _dir()
    path = os.path.join(d, "embed-%s.json" % video_id)
    emb = _load_json(path)
    if not (emb and time.time() - emb.get("fetched", 0) < EMBED_TTL and isinstance(emb.get("context"), dict)):
        fresh = _embed(video_id)
        fresh["fetched"] = int(time.time())
        _write(path, json.dumps(fresh))
        _prune(d)
        emb = fresh
    _, sts = _player(emb["player"])
    return {"player": emb["player"], "sts": sts, "fetched": emb["fetched"],
            "embed": {"context": json.dumps(emb["context"], ensure_ascii=False, separators=(",", ":")),
                      "flags": emb.get("flags") or "", "visitor": emb["visitor"],
                      "clientVersion": emb["clientVersion"], "userAgent": emb.get("userAgent") or UA}}
