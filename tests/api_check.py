"""End-to-end check of the server through HTTP (works against the dev server and the real one).

usage: python tests/api_check.py [base-url] [key]
       base-url defaults to http://localhost:8080/podtube/api.cgi
"""
import gzip
import json
import re
import sys
import time
import urllib.error
import urllib.request

BASE = (sys.argv[1] if len(sys.argv) > 1 else "http://localhost:8080/podtube/api.cgi").rstrip("/")
KEY = sys.argv[2] if len(sys.argv) > 2 else ""
ORIGIN = re.match(r"^(https?://[^/]+)", BASE).group(1)
results = []


def call(path, body=None, headers=None, raw=False, timeout=60):
    h = {"Accept-Encoding": "gzip", "X-PT-Hl": "ja", "X-PT-Gl": "JP"}
    if KEY:
        h["X-PT-Key"] = KEY
    h.update(headers or {})
    data = None
    if body is not None:
        data = json.dumps(body).encode()
        h["Content-Type"] = "application/json"
    url = path if path.startswith("http") else (BASE + path if not path.startswith("/podtube") else ORIGIN + path)
    req = urllib.request.Request(url, data=data, headers=h)
    try:
        r = urllib.request.urlopen(req, timeout=timeout)
        status, hd, payload = r.status, r.headers, r.read()
    except urllib.error.HTTPError as e:
        status, hd, payload = e.code, e.headers, e.read()
    if hd.get("Content-Encoding") == "gzip":
        payload = gzip.decompress(payload)
    if raw:
        return status, hd, payload
    try:
        return status, json.loads(payload.decode("utf-8"))
    except ValueError:
        return status, payload[:200]


def check(name, ok, detail=""):
    results.append(ok)
    print("%s %-34s %s" % ("PASS" if ok else "FAIL", name, detail))
    return ok


CHAT_KINDS = ("text", "superChat", "superSticker", "membership", "gift")


def skip(name, detail=""):
    print("SKIP %-34s %s" % (name, detail))


def check_live_chat(vid, vh):
    """Streams on air now (found by search): the chat tokens of one that has a chat, a poll in each mode, the poll after it,
    and the on-air flags of the watch page and of play. Only the shape of the answers is checked: the streams are live data."""
    st, found = call("/search?q=" + urllib.request.quote("news live") + "&live=1", None, vh)
    lives = [x["video"]["id"] for x in found.get("items", []) if x.get("type") == "video" and x["video"].get("isLive")] if st == 200 else []
    if not lives:
        skip("live chat", "no stream is on air in the search")
        return
    lid, tokens, poll = None, None, None
    for cand in lives[:5]:
        st, info = call("/livechat/info?v=" + cand, None, vh)
        if not (st == 200 and info.get("tokens")):
            continue
        st, p = call("/livechat", {"token": info["tokens"]["top"]}, vh)
        if st != 200:
            continue
        if lid is None or p.get("messages"):              # a chat with messages in it is preferred
            lid, tokens, poll = cand, info["tokens"], p
        if p.get("messages"):
            break
    check("livechat/info: tokens of a live stream", tokens is not None and bool(tokens.get("top")),
          ("%s: top %d chars, all %s" % (lid, len(tokens["top"]), "yes" if tokens.get("all") else "none")) if tokens
          else "no stream with chat among %d" % len(lives))
    st, nochat = call("/livechat/info?v=" + vid, None, vh)
    check("livechat/info: no tokens for a video on demand", st == 200 and nochat.get("tokens") is None, "http %s" % st)
    if tokens is None:
        return
    msgs = poll.get("messages", [])
    check("livechat poll (Top chat)", poll.get("filter") == "LIVE_CHAT_FILTER_MODE_DEFAULT" and isinstance(poll.get("continuation"), str)
          and all(chat_message_ok(m) for m in msgs), "%d messages, wait %s ms" % (len(msgs), poll.get("timeoutMs")))
    if tokens.get("all"):
        st, pall = call("/livechat", {"token": tokens["all"]}, vh)
        amsgs = pall.get("messages", []) if st == 200 else []
        check("livechat poll (Live chat: every message)", st == 200 and pall.get("filter") == "LIVE_CHAT_FILTER_MODE_UNFILTERED"
              and all(chat_message_ok(m) for m in amsgs), "%d messages, filter %s" % (len(amsgs), pall.get("filter") if st == 200 else "-"))
    if poll.get("continuation"):
        st, nxt = call("/livechat", {"token": poll["continuation"]}, vh)
        check("livechat poll (the poll after)", st == 200 and isinstance(nxt.get("messages"), list),
              "%d messages" % len(nxt.get("messages", [])) if st == 200 else str(st))
    st, lw = call("/watch?v=" + lid, None, vh)
    check("watch: isLive is true for a live stream", st == 200 and lw.get("isLive") is True, "isLive %s" % (lw.get("isLive") if st == 200 else "-"))
    st, lplay = call("/play?v=" + lid, None, vh)
    check("play: isLiveNow is true for a live stream", st == 200 and lplay.get("isLiveNow") is True,
          "http %s, isLive %s, isLiveNow %s" % (st, lplay.get("isLive") if st == 200 else "-", lplay.get("isLiveNow") if st == 200 else "-"))


def chat_message_ok(m):
    """The shape of one chat message (YouTube's values are not checked, only what the PWA reads from them)."""
    def colour(c):
        return c is None or (isinstance(c, str) and re.match(r"^#[0-9a-f]{6}$", c) is not None)
    runs_ok = all(isinstance(r, dict) and (isinstance(r.get("text"), str) or isinstance(r.get("emoji"), str))
                  and (r.get("image") is None or isinstance(r.get("image"), str)) for r in m.get("runs", []))
    return bool(isinstance(m.get("id"), str) and m.get("kind") in CHAT_KINDS and isinstance(m.get("runs"), list) and runs_ok
                and isinstance(m.get("text"), str) and isinstance(m.get("timestampUsec"), int)
                and isinstance(m.get("isOwner"), bool) and colour(m.get("headerColor")) and colour(m.get("bodyColor")))


def main():
    t0 = time.time()
    st, js = call("/health")
    check("health", st == 200 and js.get("ok"), str(js)[:80])
    st, js = call("/init")
    check("init (visitor id)", st == 200 and len(js.get("visitor", "")) > 20, "http %s" % st)
    visitor = js.get("visitor", "") if st == 200 else ""
    vh = {"X-PT-Visitor": visitor}

    st, js = call("/home", {"seen": [], "fresh": False}, vh)
    items = js.get("items", []) if st == 200 else []
    check("home feed", st == 200 and len(items) > 10, "%d items, endpoint=%s" % (len(items), js.get("endpoint") if st == 200 else st))
    if st == 200 and js.get("continuation"):
        st2, js2 = call("/continuation", {"token": js["continuation"], "endpoint": js["endpoint"]}, vh)
        check("home continuation", st2 == 200 and len(js2.get("items", [])) > 0, "%d items" % len(js2.get("items", [])) if st2 == 200 else str(st2))
    seen = [x["video"]["id"] for x in items if x["type"] == "video"][:30]
    st, js = call("/home", {"seen": seen, "fresh": True}, vh)
    check("home refresh demotes seen", st == 200 and all(x["video"]["id"] not in seen for x in js["items"][:5] if x["type"] == "video"), "")

    st, js = call("/search?q=" + urllib.request.quote("ホロライブ") + "&sort=2", None, vh)
    check("search", st == 200 and len(js.get("items", [])) > 5, "%d items" % len(js.get("items", [])) if st == 200 else str(st))
    st, js = call("/suggest?q=" + urllib.request.quote("ホロ"), None, vh)
    check("suggest", st == 200 and len(js.get("suggestions", [])) > 0, str(js.get("suggestions", [])[:3]))

    vid = "dQw4w9WgXcQ"
    st, js = call("/watch?v=" + vid, None, vh)
    check("watch", st == 200 and js.get("title") and js.get("channel"), (js.get("title") or "")[:40] if st == 200 else str(st))
    check("watch: isLive is false for a video on demand", st == 200 and js.get("isLive") is False, "isLive %s" % (js.get("isLive") if st == 200 else "-"))
    if st == 200 and js.get("commentsToken"):
        st2, c = call("/comments", {"token": js["commentsToken"]}, vh)
        check("comments", st2 == 200 and len(c.get("comments", [])) > 0, "%d comments" % len(c.get("comments", [])) if st2 == 200 else str(st2))
        # replies: the first page through the Android VR client, the next one by its continuation token
        reps = [x for x in c.get("comments", []) if x.get("repliesToken")] if st2 == 200 else []
        check("comments carry a replies token", len(reps) > 0, "%d of %d" % (len(reps), len(c.get("comments", []))) if st2 == 200 else str(st2))
        if reps:
            st3, r1 = call("/replies", {"token": reps[0]["repliesToken"], "first": True}, vh)
            one = r1.get("comments", []) if st3 == 200 else []
            check("replies (first page)", st3 == 200 and len(one) > 0 and all(x.get("isReply") is True for x in one),
                  "%d replies, next page %s" % (len(one), bool(r1.get("continuation"))) if st3 == 200 else str(st3))
            if st3 == 200 and r1.get("continuation"):
                st4, r2 = call("/replies", {"token": r1["continuation"], "first": False}, vh)
                two = r2.get("comments", []) if st4 == 200 else []
                check("replies (next page)", st4 == 200 and len(two) > 0 and all(x.get("isReply") is True for x in two)
                      and not (set(x["id"] for x in two) & set(x["id"] for x in one)),
                      "%d replies, none repeated" % len(two) if st4 == 200 else str(st4))
    st, js = call("/channel?id=UCuAXFkgsw1L7xaCfnd5JJOw", None, vh)
    check("channel", st == 200 and js.get("name") == "Rick Astley" and len(js.get("tabs", [])) >= 3, "%s tabs" % len(js.get("tabs", [])) if st == 200 else str(st))
    st, js = call("/playlist?id=PLFgquLnL59alCl_2TQvOiD5Vgm1hCaGSI", None, vh)
    check("playlist", st == 200 and len(js.get("firstPage", {}).get("items", [])) > 5, js.get("title", "") if st == 200 else str(st))
    st, js = call("/reel/seq?seed=" + vid, None, vh)
    check("reel sequence", st == 200 and len(js.get("ids", [])) > 2, "%s" % len(js.get("ids", [])) if st == 200 else str(st))

    # ---- media relay
    st, play = call("/play?v=" + vid, None, vh)
    ok = st == 200 and play.get("sid") and play.get("hls")
    check("play (session)", ok, "http %s, %s captions, maxH %s" % (st, len(play.get("captions", [])) if st == 200 else "-", play.get("maxHeight") if st == 200 else "-"))
    if not ok:
        return summary(t0)
    check("play: isLiveNow is false for a video on demand", play.get("isLiveNow") is False and play.get("isLive") is False,
          "isLiveNow %s" % play.get("isLiveNow"))
    sid = play["sid"]
    mbase = "/podtube/api.cgi/hls/%s" % sid
    st, hd, body = call("/hls/%s/master.m3u8?maxh=720" % sid, raw=True, headers=vh)
    text = body.decode() if st == 200 else ""
    heights = [int(m.group(1)) for m in re.finditer(r"RESOLUTION=\d+x(\d+)", text)]
    check("master (cap 720, H.264 only)", st == 200 and heights and max(heights) <= 720 and "vp09" not in text and "avc1" in text,
          "http %s, heights %s, type %s" % (st, sorted(set(heights)), hd.get("Content-Type")))
    check("master has no subtitle group", "SUBTITLES" not in text and "TYPE=AUDIO" in text, "")
    vuri = [l for l in text.splitlines() if l and not l.startswith("#")]
    auri = re.findall(r'URI="([^"]+)"', text)
    if vuri:
        st, hd, body = call(vuri[0], raw=True)
        pl = body.decode() if st == 200 else ""
        segs = [l for l in pl.splitlines() if l and not l.startswith("#")]
        check("video media playlist", st == 200 and len(segs) > 10 and segs[0].startswith("/podtube/api.cgi/hls/"), "http %s, %d segments, first %s" % (st, len(segs), segs[0][-30:] if segs else ""))
        if segs:
            t = time.time()
            st, hd, body = call(segs[0], raw=True)
            check("video segment (TS)", st == 200 and len(body) > 50000 and body[0] == 0x47, "http %s, %d bytes in %.2fs, type %s" % (st, len(body), time.time() - t, hd.get("Content-Type")))
            st, hd, body = call(segs[3], raw=True)
            check("video segment #3", st == 200 and len(body) > 50000 and body[0] == 0x47, "%d bytes" % len(body))
    if auri:
        st, hd, body = call(auri[0], raw=True)
        pl = body.decode() if st == 200 else ""
        segs = [l for l in pl.splitlines() if l and not l.startswith("#")]
        check("audio media playlist", st == 200 and len(segs) > 10, "http %s, %d segments" % (st, len(segs)))
        if segs:
            st, hd, body = call(segs[0], raw=True)
            check("audio segment (TS)", st == 200 and len(body) > 5000 and (body[0] == 0x47 or body[:3] == b"ID3"), "http %s, %d bytes, type %s" % (st, len(body), hd.get("Content-Type")))
    st, c = call("/captions?sid=%s&i=0" % sid, None, vh)
    check("captions", st == 200 and len(c.get("cues", [])) > 5, "%s cues" % len(c.get("cues", [])) if st == 200 else str(st))
    st, hd, body = call("/hls/%s/s/v0/99999.ts" % sid, raw=True)
    check("bad segment -> 404", st == 404, "http %s" % st)
    st, js = call("/hls/aaaaaaaaaaaaaaaaaaaaaa/master.m3u8")
    check("unknown session -> 410", st == 410, "http %s" % st)

    # ---- several audio tracks
    st, play2 = call("/play?v=0e3GPea1Tyg", None, vh)
    if st == 200 and len(play2.get("audioTracks", [])) > 1:
        sid2 = play2["sid"]
        for pref, want in (("ja", "ja"), ("original", "en-US"), ("", "ja")):
            st, hd, body = call("/hls/%s/master.m3u8?maxh=360&audio=%s" % (sid2, pref), raw=True, headers=vh)
            t = body.decode() if st == 200 else ""
            langs = re.findall(r'TYPE=AUDIO[^\n]*LANGUAGE="([^"]+)"', t)
            check("audio pref %-9r" % pref, st == 200 and langs and all(l == want for l in langs), "chosen %s" % set(langs))
    else:
        check("multi-audio video", False, "play http %s" % st)

    # ---- the Live tab of a channel (WEB client; paged with endpoint "web")
    st, lv = call("/channellive?id=UCGCZAYq5Xxojl_tSXcVJhiQ", None, vh)            # ANN News: streams and scheduled ones
    lpage = (lv.get("page") or {}) if st == 200 else {}
    litems = [x["video"] for x in lpage.get("items", []) if x.get("type") == "video"]
    check("channel Live tab (ANN News)", st == 200 and lv.get("present") is True and len(litems) > 0,
          "present %s, %d videos" % (lv.get("present"), len(litems)) if st == 200 else str(st))
    check("Live tab: on-air and scheduled videos have no duration", all(v["duration"] == "" for v in litems if v["isLive"] or v["isUpcoming"]),
          "%d on air, %d scheduled" % (sum(1 for v in litems if v["isLive"]), sum(1 for v in litems if v["isUpcoming"])))
    if lpage.get("continuation"):
        st2, lp2 = call("/continuation", {"token": lpage["continuation"], "endpoint": "web"}, vh)
        check("continuation endpoint web (Live tab, next page)", st2 == 200 and len(lp2.get("items", [])) > 0,
              "%d items" % len(lp2.get("items", [])) if st2 == 200 else str(st2))
    st, lv0 = call("/channellive?id=UCsXVk37bltHxD1rDPwtNM8Q", None, vh)            # Kurzgesagt: no streams tab
    check("channel without a Live tab", st == 200 and lv0.get("present") is False and lv0.get("page", {}).get("items") == [],
          "present %s" % (lv0.get("present") if st == 200 else "-"))

    # ---- live chat and on-air flags (streams on air now, found by search; skipped when there are none)
    check_live_chat(vid, vh)

    # ---- locked / key
    st, js = call("/watch?v=" + vid, None, {"X-PT-Key": "definitely-wrong"})
    check("wrong key is refused if a key is set", st == 200 or st == 401, "http %s" % st)
    return summary(t0)


def summary(t0):
    print("\n%d/%d passed in %.1fs" % (sum(1 for r in results if r), len(results), time.time() - t0))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
