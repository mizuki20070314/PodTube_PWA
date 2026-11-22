"""Checks for the keyless image relay, api.cgi/img (srv/podtube/api.py, serve_img).

usage:
  python tests/img_relay_check.py                 offline checks: policy, redirects, size cap, types, HEAD, key
                                                  bypass. No network: the upstream is replaced by a table.
  python tests/img_relay_check.py --live [base]   the offline checks, then live checks against a running server with
                                                  real avatar URLs from tdeck/test/native/fixtures. Default base:
                                                  http://127.0.0.1:8130/podtube/api.cgi
                                                  Start the dev server first, e.g.  PT_KEY=secret python3
                                                  tests/devserver.py 8130

The relay must answer without an access key; the other routes must still ask for one (checked on the way).
Exit status is 0 when every check passed.
"""
import glob
import io
import os
import re
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRV = os.path.join(ROOT, "srv")
FIXTURES = os.path.join(ROOT, "tdeck", "test", "native", "fixtures")
JPEG_MAGIC = b"\xff\xd8\xff"
results = []


def check(name, ok, detail=""):
    results.append((name, bool(ok)))
    print("%s  %s%s" % ("ok  " if ok else "FAIL", name, ("  [" + detail + "]") if detail else ""))


# ---------------------------------------------------------------------------------------------------------------------
# offline: the server code with a fake upstream
# ---------------------------------------------------------------------------------------------------------------------

class FakeResp(object):
    """What _img_open returns: a status, headers (a plain dict is enough here), and a body to read."""

    def __init__(self, status=200, ctype="image/jpeg", body=JPEG_MAGIC + b"x" * 200, content_length=True):
        self.status = status
        self.headers = {"Content-Type": ctype}
        if content_length:
            self.headers["Content-Length"] = str(len(body))
        self._buf = io.BytesIO(body)

    def read(self, n=-1):
        return self._buf.read(n)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False


def redirect(url, location):
    return urllib.error.HTTPError(url, 302, "Found", {"Location": location}, io.BytesIO(b""))


def http_status(url, code):
    return urllib.error.HTTPError(url, code, "x", {}, io.BytesIO(b"upstream body"))


def install_upstream(api, table):
    """Replaces the upstream opener. table: URL -> FakeResp, or an exception instance to raise. Returns the call log."""
    calls = []

    def fake(url):
        calls.append(url)
        r = table.get(url)
        if r is None:
            raise urllib.error.URLError("no fake for " + url)
        if isinstance(r, BaseException):
            raise r
        return r

    api._img_open = fake
    return calls


def call(api, u, method="GET", key=None, path_info="/img"):
    """One request through the real CGI dispatcher. Returns (status, lower-case headers, body)."""
    env = {"REQUEST_METHOD": method, "PATH_INFO": path_info, "SCRIPT_NAME": "/podtube/api.cgi"}
    env["QUERY_STRING"] = "" if u is None else "u=" + urllib.parse.quote(u, safe="")
    if key is not None:
        env["HTTP_X_PT_KEY"] = key
    out = io.BytesIO()
    api.handle(env, io.BytesIO(b""), out)
    raw = out.getvalue()
    head, _, body = raw.partition(b"\r\n\r\n")
    lines = head.decode("latin-1").split("\r\n")
    status = int(lines[0].split()[1])
    headers = {}
    for line in lines[1:]:
        k, _, v = line.partition(":")
        headers[k.strip().lower()] = v.strip()
    return status, headers, body


def offline():
    os.environ["PT_HOME"] = tempfile.mkdtemp(prefix="pt-img-check-")   # config.py reads PT_HOME at import time
    sys.path.insert(0, SRV)
    from podtube import api

    ok_url = "https://yt3.ggpht.com/ytc/AIdro_kVKEa-EG-3DL3jnIwzZ13S4zo8G57by8Gq-nJLBOcuqg=s88-c-k-c0x00ffffff-no-rj"
    jpeg = FakeResp()

    # --- what is allowed (no upstream call for the rejected ones) -----------------------------------------------
    for host in sorted(api.IMG_HOSTS):
        u = "https://%s/x/abc=s88" % host
        calls = install_upstream(api, {u: FakeResp()})
        st, _, _ = call(api, u)
        check("allowed host %s" % host, st == 200 and calls == [u], "status %d" % st)

    rejected = [
        ("missing u", None),
        ("empty u", ""),
        ("plain http", "http://yt3.ggpht.com/ytc/x=s88"),
        ("other host", "https://example.com/x.jpg"),
        ("suffix trick", "https://yt3.ggpht.com.example.com/x"),
        ("host in query", "https://evil.example/?x=yt3.ggpht.com"),
        ("userinfo", "https://user@yt3.ggpht.com/x"),
        ("explicit port", "https://yt3.ggpht.com:8443/x"),
        ("empty port", "https://yt3.ggpht.com:/x"),
        ("backslash", "https://yt3.ggpht.com/x\\@evil.example"),
        ("space", "https://yt3.ggpht.com/a b"),
        ("trailing dot host", "https://yt3.ggpht.com./x"),
        ("fragment", "https://yt3.ggpht.com/x#frag"),
        ("loopback", "https://127.0.0.1/x"),
        ("metadata address", "https://169.254.169.254/latest/meta-data"),
        ("javascript scheme", "javascript:alert(1)"),
        ("localhost", "https://localhost/x"),
        ("look-alike host", "https://i.ytimg.com.evil/x"),
        ("too long", "https://yt3.ggpht.com/" + "a" * 1100),
    ]
    for name, u in rejected:
        calls = install_upstream(api, {})
        st, _, body = call(api, u)
        check("rejected: " + name, st == 400 and calls == [], "status %d" % st)

    # uppercase host names are the same host (urllib lower-cases them)
    calls = install_upstream(api, {"https://YT3.GGPHT.COM/x": FakeResp()})
    st, _, _ = call(api, "https://YT3.GGPHT.COM/x")
    check("uppercase host accepted", st == 200, "status %d" % st)

    # --- the answer to an allowed image --------------------------------------------------------------------------
    calls = install_upstream(api, {ok_url: jpeg})
    st, hd, body = call(api, ok_url)
    check("avatar /ytc/ answers 200 image/jpeg", st == 200 and hd.get("content-type") == "image/jpeg", "%d %s" % (st, hd.get("content-type")))
    check("avatar body is the upstream bytes", body == jpeg._buf.getvalue() and body.startswith(JPEG_MAGIC))
    check("cache-control public max-age=86400", hd.get("cache-control") == "public, max-age=86400", hd.get("cache-control", ""))
    check("content-length matches body", hd.get("content-length") == str(len(body)))
    check("no content-encoding on an image", "content-encoding" not in hd)
    check("nosniff header set", hd.get("x-content-type-options") == "nosniff")

    calls = install_upstream(api, {ok_url: FakeResp()})
    st, hd, body = call(api, ok_url, method="HEAD")
    check("HEAD: 200 with headers and no body", st == 200 and body == b"" and hd.get("content-length") == str(len(JPEG_MAGIC) + 200),
          "%d len=%s body=%d" % (st, hd.get("content-length"), len(body)))

    for ctype in ("image/webp", "image/png"):
        install_upstream(api, {ok_url: FakeResp(ctype=ctype)})
        st, hd, _ = call(api, ok_url)
        check("allowed type %s passes" % ctype, st == 200 and hd.get("content-type") == ctype, str(st))

    # --- upstream answers that must not be passed on -----------------------------------------------------------------
    refused = [
        ("html page", FakeResp(ctype="text/html; charset=utf-8", body=b"<html>")),
        ("gif", FakeResp(ctype="image/gif", body=b"GIF89a")),
        ("svg", FakeResp(ctype="image/svg+xml", body=b"<svg/>")),
        ("no content type", FakeResp(ctype="", body=JPEG_MAGIC)),
        ("declared too large", FakeResp(body=b"x" * (512 * 1024 + 1))),
        ("streamed too large", FakeResp(body=b"x" * (512 * 1024 + 1), content_length=False)),
        ("partial content status", FakeResp(status=206)),
    ]
    for name, resp in refused:
        install_upstream(api, {ok_url: resp})
        st, _, body = call(api, ok_url)
        check("refused: " + name, st == 502, "status %d" % st)

    install_upstream(api, {ok_url: FakeResp(body=b"x" * (512 * 1024), content_length=True)})
    st, _, _ = call(api, ok_url)
    check("exactly 512 KB is passed", st == 200, "status %d" % st)

    # --- redirects: each hop is checked, a host outside the list is refused -----------------------------------
    hop2 = "https://yt3.googleusercontent.com/ytc/AIdro_kVKEa-EG-3DL3jnIwzZ13S4zo8G57by8Gq-nJLBOcuqg=s88"
    calls = install_upstream(api, {ok_url: redirect(ok_url, hop2), hop2: FakeResp()})
    st, _, _ = call(api, ok_url)
    check("redirect to an allowed host is followed", st == 200 and calls == [ok_url, hop2], "status %d" % st)

    rel = "https://yt3.ggpht.com/ytc/other=s88"
    calls = install_upstream(api, {ok_url: redirect(ok_url, "/ytc/other=s88"), rel: FakeResp()})
    st, _, _ = call(api, ok_url)
    check("relative redirect resolved against the host", st == 200 and calls == [ok_url, rel], "status %d" % st)

    evil = "https://evil.example/x.jpg"
    calls = install_upstream(api, {ok_url: redirect(ok_url, evil), evil: FakeResp()})
    st, _, _ = call(api, ok_url)
    check("redirect to another host refused", st == 502 and evil not in calls, "status %d calls %d" % (st, len(calls)))

    down = "http://yt3.ggpht.com/ytc/x=s88"
    calls = install_upstream(api, {ok_url: redirect(ok_url, down), down: FakeResp()})
    st, _, _ = call(api, ok_url)
    check("redirect to plain http refused", st == 502 and down not in calls, "status %d" % st)

    calls = install_upstream(api, {ok_url: redirect(ok_url, ok_url)})
    st, _, _ = call(api, ok_url)
    check("redirect loop is bounded", st == 502 and len(calls) == api.IMG_MAX_HOPS + 1, "status %d calls %d" % (st, len(calls)))

    # --- upstream failures ----------------------------------------------------------------------------------------
    install_upstream(api, {ok_url: http_status(ok_url, 404)})
    st, _, _ = call(api, ok_url)
    check("upstream 404 answers 404", st == 404, str(st))
    install_upstream(api, {ok_url: http_status(ok_url, 410)})
    st, _, _ = call(api, ok_url)
    check("upstream 410 answers 404", st == 404, str(st))
    install_upstream(api, {ok_url: http_status(ok_url, 500)})
    st, _, _ = call(api, ok_url)
    check("upstream 500 answers 502", st == 502, str(st))
    install_upstream(api, {ok_url: urllib.error.URLError("timed out")})
    st, _, _ = call(api, ok_url)
    check("upstream unreachable answers 502", st == 502, str(st))

    # --- the key: the relay needs none, the other routes still do -----------------------------------------------
    install_upstream(api, {ok_url: FakeResp()})
    st, _, _ = call(api, ok_url)
    check("no access key needed for img", st == 200, str(st))
    st, _, _ = call(api, ok_url, key="wrong-key")
    check("a wrong key does not matter for img", st == 200, str(st))
    st, _, _ = call(api, None, path_info="/init")
    check("another route still needs the key", st == 401, str(st))

    # --- methods ------------------------------------------------------------------------------------------------
    st, _, _ = call(api, ok_url, method="POST")
    check("POST refused", st == 405, str(st))


# ---------------------------------------------------------------------------------------------------------------------
# live: real avatar URLs from the fixtures, against a running server
# ---------------------------------------------------------------------------------------------------------------------

_URL_RE = re.compile(r"https://(?:yt3\.ggpht\.com|yt3\.googleusercontent\.com|lh3\.googleusercontent\.com|i\.ytimg\.com)/[^\"\\\s]+")


def fixture_urls():
    seen = []
    for path in sorted(glob.glob(os.path.join(FIXTURES, "*.json"))):
        with open(path, "r", encoding="utf-8") as f:
            for m in _URL_RE.finditer(f.read()):
                if m.group(0) not in seen:
                    seen.append(m.group(0))
    return seen


def http(url, method="GET", headers=None):
    req = urllib.request.Request(url, method=method, headers=dict(headers or {}))
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, dict((k.lower(), v) for k, v in r.headers.items()), r.read()
    except urllib.error.HTTPError as e:
        return e.code, dict((k.lower(), v) for k, v in e.headers.items()), e.read()


def live(base):
    base = base.rstrip("/")
    urls = fixture_urls()
    ytc = [u for u in urls if "yt3.ggpht.com/ytc/" in u]
    plain = [u for u in urls if "yt3.ggpht.com/" in u and "/ytc/" not in u]
    gcu = [u for u in urls if "yt3.googleusercontent.com/" in u]
    ytimg = [u for u in urls if "i.ytimg.com/" in u]
    check("fixtures contain /ytc/ avatars", len(ytc) > 0, "%d found" % len(ytc))
    picks = ytc[:3] + plain[:1] + gcu[:1] + ytimg[:1]
    print("live base: %s  (%d sample URLs)" % (base, len(picks)))

    first_len = None
    for u in picks:
        target = "%s/img?u=%s" % (base, urllib.parse.quote(u, safe=""))
        t0 = time.time()
        st, hd, body = http(target, headers={"Accept-Encoding": "gzip"})
        dt = time.time() - t0
        short = u.replace("https://", "")[:60]
        check("GET %s -> image/jpeg" % short, st == 200 and hd.get("content-type") == "image/jpeg" and body.startswith(JPEG_MAGIC),
              "%d %s %d bytes %.2fs" % (st, hd.get("content-type"), len(body), dt))
        check("  cache-control public max-age=86400", hd.get("cache-control") == "public, max-age=86400", hd.get("cache-control", ""))
        check("  not gzipped even when asked", "content-encoding" not in hd)
        check("  size within 512 KB", len(body) <= 512 * 1024, str(len(body)))
        if first_len is None:
            first_len = (target, len(body))

    if first_len:
        target, n = first_len
        st, hd, body = http(target, method="HEAD")
        check("HEAD same URL: 200, same length, no body", st == 200 and hd.get("content-length") == str(n) and body == b"",
              "%d len=%s body=%d" % (st, hd.get("content-length"), len(body)))

    bad = [
        ("disallowed host", "https://example.com/a.jpg"),
        ("plain http", "http://yt3.ggpht.com/ytc/AIdro_x=s88"),
        ("port", "https://yt3.ggpht.com:8443/ytc/AIdro_x=s88"),
    ]
    for name, u in bad:
        st, _, body = http("%s/img?u=%s" % (base, urllib.parse.quote(u, safe="")))
        check("live rejected: " + name, st == 400, "status %d" % st)

    st, _, _ = http(base + "/init")
    check("live: init still needs the key", st == 401, "status %d" % st)
    st, _, _ = http(base + "/health")
    check("live: health answers without key", st == 200, "status %d" % st)


def main():
    args = sys.argv[1:]
    offline()
    if args and args[0] == "--live":
        base = args[1] if len(args) > 1 else "http://127.0.0.1:8130/podtube/api.cgi"
        live(base)
    failed = [n for n, ok in results if not ok]
    print("%d checks, %d failed" % (len(results), len(failed)))
    for n in failed:
        print("  failed: " + n)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
