"""Checks the signature / n solver of the server (ejs/player, ejs/solve) and the stream URLs it makes.

usage: python tests/ejs_check.py [api-base-url] [--key-file FILE] [--video ID ...]
  api-base-url  default http://localhost:8080/podtube/api.cgi (tests/devserver.py)
  --key-file    the access key, read from this file and never printed (no key: the key checks are skipped)
  --video       videos for the live part (default VWMOAdnXKsw and 2exWEKrUjro)

The live part is the phone's flow, run from THIS machine: googlevideo binds a stream URL to the IP that asked the
player API for it, so the WEB_EMBEDDED_PLAYER request is sent from here, and the ranged reads (0, middle, end) must
answer 206 with the solved URL. Exit code: the number of failed checks.
"""
import gzip
import http.client
import json
import re
import ssl
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

PAGE_UA = ("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) "
           "Version/15.5 Safari/605.1.15,gzip(gfe)")
PLAYER_RE = re.compile(r"^/s/player/[0-9a-f]{8}/[A-Za-z0-9_./-]+base\.js$")
results = []


def check(name, ok, detail=""):
    results.append(bool(ok))
    print("%s %-44s %s" % ("PASS" if ok else "FAIL", name, detail))
    return ok


def call(base, path, body=None, key=None, timeout=90):
    """One API call. Returns (status, parsed JSON or None). The key goes in the X-PT-Key header only."""
    h = {"Accept-Encoding": "gzip", "Accept": "application/json"}
    if key:
        h["X-PT-Key"] = key
    data = None
    if body is not None:
        data = json.dumps(body).encode("utf-8")
        h["Content-Type"] = "application/json"
    req = urllib.request.Request(base.rstrip("/") + path, data=data, headers=h)
    try:
        r = urllib.request.urlopen(req, timeout=timeout)
        status, raw, hd = r.status, r.read(), r.headers
    except urllib.error.HTTPError as e:
        status, raw, hd = e.code, e.read(), e.headers
    if hd.get("Content-Encoding") == "gzip":
        raw = gzip.decompress(raw)
    try:
        return status, json.loads(raw.decode("utf-8"))
    except ValueError:
        return status, None


def youtube_post(endpoint, body, headers):
    req = urllib.request.Request("https://www.youtube.com/youtubei/v1/%s?prettyPrint=false" % endpoint,
                                 data=json.dumps(body).encode("utf-8"), headers=dict(headers, **{
                                     "Content-Type": "application/json", "Origin": "https://www.youtube.com"}),
                                 method="POST")
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read().decode("utf-8"))


def ranged(url, rng):
    """(status, bytes read, Content-Range) of one ranged GET from this machine."""
    u = urllib.parse.urlsplit(url)
    conn = http.client.HTTPSConnection(u.hostname, 443, timeout=60, context=ssl.create_default_context())
    conn.request("GET", u.path + "?" + u.query, headers={"Range": rng, "User-Agent": PAGE_UA})
    r = conn.getresponse()
    n = len(r.read())
    conn.close()
    return r.status, n, r.getheader("Content-Range")


def wait_ready(url, max_s=12.0):
    """The phone's warm-up (App/Core/pt_yt.c, pt_yt_stream_ready): 2 s, then a 1 KB range every second until 206."""
    time.sleep(2.0)
    t0 = time.time()
    last = None
    while True:
        last = ranged(url, "bytes=0-1023")[0]
        if last == 206 or time.time() - t0 > max_s - 2.0:
            return last
        time.sleep(1.0)


def server_checks(base, key):
    st, js = call(base, "/ejs/player", key=key)
    check("ejs/player: the current player", st == 200 and js and PLAYER_RE.match(js.get("player", "") or "")
          and isinstance(js.get("sts"), int) and 10000 <= js["sts"] < 10**8 and isinstance(js.get("fetched"), int),
          "http %s, player %s, sts %s" % (st, (js or {}).get("player", "-")[:24], (js or {}).get("sts")))
    st, js = call(base, "/ejs/player?v=bad", key=key)
    check("ejs/player: a bad video id is refused", st == 400, "http %s" % st)
    st, js = call(base, "/ejs/solve", {"player": "/etc/passwd", "s": [], "n": ["abc"]}, key=key)
    check("ejs/solve: a bad player path is refused", st == 400, "http %s" % st)
    st, js = call(base, "/ejs/solve", {"player": "/s/player/b6fad11a/../../x/base.js", "s": [], "n": ["abc"]}, key=key)
    check("ejs/solve: a player path with .. is refused", st == 400, "http %s" % st)
    st, js = call(base, "/ejs/solve", {"player": "/s/player/b6fad11a/x/base.js", "s": [], "n": ['a"b']}, key=key)
    check("ejs/solve: a challenge with quotes is refused", st == 400, "http %s" % st)
    st, js = call(base, "/ejs/solve", {"player": "/s/player/b6fad11a/x/base.js", "s": [],
                                       "n": ["a%d" % i for i in range(9)]}, key=key)
    check("ejs/solve: more than 8 challenges is refused", st == 400, "http %s" % st)
    st, js = call(base, "/ejs/solve", {"player": "/s/player/b6fad11a/x/base.js", "s": [], "n": []}, key=key)
    check("ejs/solve: no challenges is refused", st == 400, "http %s" % st)
    if key:
        st, js = call(base, "/ejs/player", key="definitely-wrong")
        check("ejs/player: a wrong key is refused", st == 401, "http %s" % st)
        st, js = call(base, "/ejs/solve", {"player": "/s/player/b6fad11a/x/base.js", "s": [], "n": ["a"]})
        check("ejs/solve: no key is refused", st == 401, "http %s" % st)


def live(base, key, vid):
    st, info = call(base, "/ejs/player?v=" + vid, key=key)
    emb = (info or {}).get("embed") if st == 200 else None
    if not check("%s: player and embed context" % vid, isinstance(emb, dict) and PLAYER_RE.match(info.get("player", "") or ""),
                 "http %s" % st):
        return False
    ctx = json.loads(emb["context"])
    client = ctx.get("client", {})
    check("%s: WEB_EMBEDDED_PLAYER context" % vid, client.get("clientName") == "WEB_EMBEDDED_PLAYER"
          and isinstance(ctx.get("thirdParty", {}).get("embeddedPlayerContext"), dict)
          and ctx["thirdParty"].get("embedUrl") == "https://www.reddit.com/", "clientVersion %s" % client.get("clientVersion"))
    cpc = {"html5Preference": "HTML5_PREF_WANTS", "signatureTimestamp": info["sts"]}
    if emb.get("flags"):
        cpc["encryptedHostFlags"] = emb["flags"]
    body = {"context": ctx, "videoId": vid, "contentCheckOk": True, "racyCheckOk": True,
            "playbackContext": {"contentPlaybackContext": cpc}}
    headers = {"X-YouTube-Client-Name": "56", "X-YouTube-Client-Version": emb["clientVersion"],
               "X-Goog-Visitor-Id": emb["visitor"], "User-Agent": emb["userAgent"], "Accept-Language": "en-us,en;q=0.5"}
    pr = youtube_post("player", body, headers)
    ps = pr.get("playabilityStatus", {}).get("status")
    fmts = pr.get("streamingData", {}).get("formats", []) + pr.get("streamingData", {}).get("adaptiveFormats", [])
    f18 = next((f for f in fmts if f.get("itag") == 18), None)
    if not check("%s: player answer with itag 18" % vid, ps == "OK" and f18 is not None, "status %s" % ps):
        return False
    cipher = f18.get("signatureCipher") or f18.get("cipher")
    if cipher:
        q = urllib.parse.parse_qs(cipher)
        s_val, sp, base_url = q["s"][0], q.get("sp", ["signature"])[0], q["url"][0]
    else:
        s_val, sp, base_url = None, None, f18["url"]
    n_val = urllib.parse.parse_qs(urllib.parse.urlsplit(base_url).query).get("n", [None])[0]
    check("%s: the challenges of the URL" % vid, n_val is not None, "cipher %s, n length %d" % (
        bool(cipher), len(n_val or "")))
    s_list = [s_val] if s_val else []
    n_list = [n_val] if n_val else []
    t = time.time()
    st, ans = call(base, "/ejs/solve", {"player": info["player"], "s": s_list, "n": n_list}, key=key)
    secs = time.time() - t
    if not check("%s: solve" % vid, st == 200 and ans is not None and all(
            c in ans.get("n", {}) for c in n_list) and all(c in ans.get("s", {}) for c in s_list),
            "http %s, %.1f s" % (st, secs)):
        return False
    final = base_url
    if n_val:
        final = re.sub(r"([?&]n=)[^&]*", lambda m: m.group(1) + urllib.parse.quote(ans["n"][n_val], safe=""), final, count=1)
    if s_val:
        final += "&" + sp + "=" + urllib.parse.quote(ans["s"][s_val], safe="")
    st2, ans2 = call(base, "/ejs/solve", {"player": info["player"], "s": s_list, "n": n_list}, key=key)
    check("%s: the same answers again (cached)" % vid, st2 == 200 and ans2 == ans, "http %s" % st2)
    size = int(f18["contentLength"])
    ready = wait_ready(final)
    check("%s: first range within 12 s (the warm-up)" % vid, ready == 206, "last answer %s" % ready)
    ok_all = ready == 206
    for label, rng in (("start", "bytes=0-65535"), ("middle", "bytes=%d-%d" % (size // 2, size // 2 + 65535)),
                       ("end", "bytes=%d-%d" % (size - 65536, size - 1))):
        s_code, n_bytes, cr = ranged(final, rng)
        good = s_code == 206 and n_bytes == 65536 and cr is not None and cr.endswith("/%d" % size)
        ok_all = check("%s: ranged read at %s" % (vid, label), good, "http %s, %d bytes, %s" % (s_code, n_bytes, cr)) and ok_all
    return ok_all


def main(argv):
    args = list(argv)
    key = ""
    videos = []
    if "--key-file" in args:
        i = args.index("--key-file")
        with open(args[i + 1], "r", encoding="utf-8") as f:
            key = f.read().strip()
        del args[i:i + 2]
    while "--video" in args:
        i = args.index("--video")
        videos.append(args[i + 1])
        del args[i:i + 2]
    base = (args[0] if args else "http://localhost:8080/podtube/api.cgi").rstrip("/")
    videos = videos or ["VWMOAdnXKsw", "2exWEKrUjro"]
    t0 = time.time()
    print("base %s, key %s" % (base, "given (not shown)" if key else "none"))
    server_checks(base, key)
    for vid in videos:
        live(base, key, vid)
    print("\n%d/%d passed in %.1fs" % (sum(results), len(results), time.time() - t0))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
