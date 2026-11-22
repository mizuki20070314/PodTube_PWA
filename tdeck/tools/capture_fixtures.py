#!/usr/bin/env python3
import json, os, re, sys, urllib.request, urllib.parse

BASE = "https://my-dev.sakura.ne.jp/podtube/api.cgi"
CONFIG = os.environ.get("PODTUBE_CONFIG", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "include", "config.h"))

def get_key():
    env = os.environ.get("PODTUBE_ACCESS_KEY")
    if env: return env
    with open(CONFIG) as f:
        for line in f:
            m = re.search(r'PODTUBE_ACCESS_KEY\s+"([^"]+)"', line)
            if m: return m.group(1)
    raise SystemExit("no access key")

KEY = get_key()
HL, GL = "ja", "JP"

def req(method, route, params=None, body=None, visitor=None):
    url = BASE + "/" + route
    if params:
        qs = urllib.parse.urlencode({k:v for k,v in params.items() if v is not None and v != ""})
        if qs: url += "?" + qs
    headers = {"X-PT-Key": KEY, "X-PT-Hl": HL, "X-PT-Gl": GL}
    if visitor: headers["X-PT-Visitor"] = visitor
    data = None
    if body is not None:
        data = json.dumps(body).encode()
        headers["Content-Type"] = "application/json"
    r = urllib.request.Request(url, data=data, headers=headers, method=method)
    with urllib.request.urlopen(r) as resp:
        raw = resp.read()
        obj = json.loads(raw.decode("utf-8"))
        return obj

FAKE_VISITOR = "CgtGQUtFVklTSVRPUg%3D%3D"   # the shape of a visitor id, with a fake value

def scrub(obj):
    """Fixtures are published: the real visitor ids are replaced by FAKE_VISITOR when a file is written."""
    if isinstance(obj, dict):
        return {k: (FAKE_VISITOR if k in ("visitor", "_visitor") and isinstance(v, str) else scrub(v))
                for k, v in obj.items()}
    if isinstance(obj, list):
        return [scrub(v) for v in obj]
    return obj

def save(name, obj):
    outdir = os.path.join(os.path.dirname(__file__), "..", "test", "native", "fixtures")
    os.makedirs(outdir, exist_ok=True)
    path = os.path.join(outdir, name)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(scrub(obj), f, ensure_ascii=False, separators=(",", ":"))
    print("saved", name, os.path.getsize(path))

def trim(obj, max_bytes=200000):
    # If huge, keep as is but maybe truncate arrays? We'll just dump; valid JSON.
    return obj

def main():
    visitor = None
    # init
    init = req("GET", "init")
    visitor = init.get("visitor")
    save("init.json", init)
    # home
    home = req("POST", "home", body={"seen": [], "fresh": False}, visitor=visitor)
    visitor = home.get("_visitor", visitor)
    if "_visitor" in home: del home["_visitor"]
    save("home.json", home)
    # continuation of home
    tok = home.get("continuation")
    endpoint = home.get("endpoint", "browse")
    if tok:
        cont = req("POST", "continuation", body={"token": tok, "endpoint": endpoint}, visitor=visitor)
        if "_visitor" in cont: del cont["_visitor"]; visitor = cont.get("_visitor", visitor)
        save("home_continuation.json", cont)
    # search
    search = req("GET", "search", params={"q": "ヨルシカ"}, visitor=visitor)
    if "_visitor" in search: del search["_visitor"]; visitor = search.get("_visitor", visitor)
    save("search.json", search)
    # suggest
    suggest = req("GET", "suggest", params={"q": "よるしか"}, visitor=visitor)
    if "_visitor" in suggest: del suggest["_visitor"]
    save("suggest.json", suggest)
    # pick a video from home
    vid = None
    for it in home.get("items", []):
        if it.get("type") == "video":
            vid = it["video"]["id"]; break
        if it.get("type") == "shorts":
            if it.get("videos"): vid = it["videos"][0]["id"]; break
    print("video id:", vid)
    # watch
    watch = req("GET", "watch", params={"v": vid}, visitor=visitor)
    if "_visitor" in watch: del watch["_visitor"]; visitor = watch.get("_visitor", visitor)
    save("watch.json", watch)
    # comments (POST token from watch)
    ctok = watch.get("commentsToken")
    if ctok:
        comments = req("POST", "comments", body={"token": ctok}, visitor=visitor)
        if "_visitor" in comments: del comments["_visitor"]
        save("comments.json", comments)
    # channel from watch
    cid = None
    ch = watch.get("channel")
    if ch: cid = ch.get("id")
    if not cid:
        # try related
        for it in watch.get("related", {}).get("items", []):
            if it.get("type") == "video":
                cid = it["video"].get("channelId"); 
                if cid: break
    print("channel id:", cid)
    if cid:
        channel = req("GET", "channel", params={"id": cid}, visitor=visitor)
        if "_visitor" in channel: del channel["_visitor"]; visitor = channel.get("_visitor", visitor)
        save("channel.json", channel)
        # channeltab: pick a videos tab params
        tabs = channel.get("tabs", [])
        params = None
        for t in tabs:
            if "video" in t.get("title","").lower() or t.get("title","") in ("動画","Videos"):
                params = t.get("params"); break
        if params is None and tabs:
            params = tabs[0].get("params")
        if params:
            ct = req("GET", "channeltab", params={"id": cid, "params": params}, visitor=visitor)
            if "_visitor" in ct: del ct["_visitor"]
            save("channeltab.json", ct)
    # playlist from search or channel
    pid = None
    # search results
    for it in search.get("items", []):
        if it.get("type") == "playlist":
            pid = it["playlist"]["id"]; break
    if not pid and cid:
        # from channel firstPage
        for it in channel.get("firstPage", {}).get("items", []):
            if it.get("type") == "playlist":
                pid = it["playlist"]["id"]; break
    if not pid and cid:
        pl_params = None
        for t in channel.get("tabs", []):
            if "リスト" in t.get("title","") or "playlist" in t.get("title","").lower():
                pl_params = t.get("params"); break
        if pl_params:
            pct = req("GET", "channeltab", params={"id": cid, "params": pl_params}, visitor=visitor)
            if "_visitor" in pct: del pct["_visitor"]
            for it in pct.get("items", []):
                if it.get("type") == "playlist":
                    pid = it["playlist"]["id"]; break
    print("playlist id:", pid)
    if pid:
        pl = req("GET", "playlist", params={"id": pid}, visitor=visitor)
        if "_visitor" in pl: del pl["_visitor"]
        save("playlist.json", pl)
    # play metadata
    play = req("GET", "play", params={"v": vid}, visitor=visitor)
    if "_visitor" in play: del play["_visitor"]
    save("play.json", play)
    print("done")

if __name__ == "__main__":
    main()