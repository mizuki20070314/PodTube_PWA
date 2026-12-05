"""The signed-in history is the account's own list (no plays of this device mixed in), and it is asked again:
  * when the history screen comes back on screen (after a pushed screen was popped)
  * when the player is minimized or closed (not when it is expanded), and once more 15 s later
  * not while a request is on its way, not from a list scrolled down, and never with an answer for a previous account
The You tab's shelf follows the same rules.  The account is faked in the page (PT.api for acct/ and auth/ routes), so
nothing of it reaches YouTube; the lists use the real screens of the app.

usage: python tests/t_history.py [url]        (the dev server must run: python tests/devserver.py 8080)
environment: CHROME=/path/to/chrome (default /usr/bin/google-chrome)
"""
import os
import sys

from playwright.sync_api import sync_playwright

URL = sys.argv[1] if len(sys.argv) > 1 else "http://localhost:8080/podtube/"
CHROME = os.environ.get("CHROME", "/usr/bin/google-chrome")
results = []


def check(name, ok, detail=""):
    results.append(bool(ok))
    print("%s %-80s %s" % ("PASS" if ok else "FAIL", name, detail))


FAKE = r"""
(function () {
  var NOW = Date.now(), M = 60000;
  function V(id) {
    return { id: id, title: 'T-' + id, channelName: '@chan', channelId: '', channelAvatar: '', thumbnail: '', duration: '1:00',
             views: '', published: '', isLive: false, isUpcoming: false, isShort: /^S/.test(id) };
  }
  function A(ids) { return ids.map(function (id) { return { type: 'video', video: V(id) }; }); }
  function SH(ids) { return { type: 'shorts', videos: ids.map(V) }; }
  var F = window.__fake = { calls: [], delay: 0, first: null, pages: {} };
  F.first = { items: [].concat(A(['O1', 'C1']), [SH(['SX', 'S9'])],
                              A(['O2', 'O3', 'O4', 'O5', 'O6', 'O7', 'O8', 'O9', 'O10', 'O11', 'O12', 'O13', 'O14'])),
              continuation: 'tok2' };
  F.pages.tok2 = { items: A(['P1', 'P2']), continuation: null };
  F.mk = { V: V, A: A, SH: SH };
  function later(v) {
    return new Promise(function (r) { setTimeout(function () { r(JSON.parse(JSON.stringify(v))); }, F.delay); });
  }
  var origPost = PT.api.post, origGet = PT.api.get;
  PT.api.post = function (route, body, opts) {
    if (route === 'acct/browse' && body && body.browseId === 'FEhistory') { F.calls.push('browse'); return later(F.first); }
    if (route === 'continuation' && body && F.pages[body.token]) { F.calls.push(body.token); return later(F.pages[body.token]); }
    if (route.indexOf('acct/') === 0 || route.indexOf('auth/') === 0) return Promise.resolve({});
    return origPost.apply(PT.api, arguments);
  };
  PT.api.get = function (route) {
    if (route.indexOf('acct/') === 0) return Promise.resolve({});
    return origGet.apply(PT.api, arguments);
  };
  // what this device played: it must not show up in the account's lists
  PT.store.history.length = 0;
  [['LOC1', 2], ['LOC2', 30]].forEach(function (p) {
    PT.store.history.push({ video: V(p[0]), watchedAt: NOW - p[1] * M, position: 0, duration: 60 });
  });
  PT.emit('store');
  // the player: minimized, expanded or closed (what PT.emit('mini') is sent for); the watch state is put back after the event
  window.__emitMini = function (state) {
    var W = PT.watch;
    W.isActive = state !== 'closed';
    W.progress = state === 'min' ? 1 : 0;
    PT.emit('mini');
    W.isActive = false; W.progress = 0;
  };
  PT.auth.setProfile({ name: 'Test', handle: '@test', avatar: '' });
  PT.auth.adopt({ accessToken: 'x', refreshToken: 'y', expiresIn: 3600 });
})();
"""

LIST_TITLES = """(function () {
  var s = document.querySelector('.tabpane.active > .screen:not(.under)');
  var out = [];
  var found = (s && s.textContent || '').match(/T-[A-Za-z0-9]+/g) || [];
  found.forEach(function (x) { if (out.indexOf(x) < 0) out.push(x); });
  return out;
})()"""

SHELF_TITLES = """Array.prototype.map.call(document.querySelectorAll('.library .hcard .hc-title'), function (e) { return e.textContent; })"""

with sync_playwright() as p:
    browser = p.chromium.launch(executable_path=CHROME, headless=True)
    ctx = browser.new_context(viewport={"width": 390, "height": 844}, is_mobile=True, has_touch=True)
    page = ctx.new_page()
    errors = []
    page.on("pageerror", lambda e: errors.append("pageerror: %s" % e))
    page.on("console", lambda m: errors.append("console: %s" % m.text)
            if m.type == "error" and "Failed to load resource" not in m.text else None)
    page.goto(URL, wait_until="load")
    page.wait_for_function("window.PT && PT.nav && PT.nav.tabs && PT.nav.tabs.length === 4 && PT.settings")
    page.evaluate("PT.settings.uiLanguage = 'ja'")
    page.evaluate(FAKE)
    calls = lambda: page.evaluate("__fake.calls.length")  # noqa: E731
    reset = lambda: page.evaluate("__fake.calls = []")  # noqa: E731
    to_top = lambda: page.evaluate("document.querySelector('.tabpane.active > .screen:not(.under) .scroll.feed').scrollTop = 0")  # noqa: E731

    print("-- the You tab's shelf")
    page.evaluate("PT.nav.selectTab(3)")
    page.wait_for_function("document.querySelectorAll('.library .hcard').length >= 12", timeout=15000)
    shelf = page.evaluate(SHELF_TITLES)
    expect_shelf = ["T-O1", "T-C1", "T-SX", "T-S9", "T-O2", "T-O3", "T-O4", "T-O5", "T-O6", "T-O7", "T-O8", "T-O9"]
    check("shelf: the first 12 videos of the account's history (Shorts counted as videos)", shelf == expect_shelf, str(shelf))
    check("shelf: nothing of this device's plays", not any(t.startswith("T-LOC") for t in shelf), str(shelf))

    print("\n-- the history screen")
    reset()   # before the push: the first page may be short enough that the next one is asked for at once
    page.evaluate("PT.nav.push(PT.screens.accountList('history'))")
    page.wait_for_function("document.querySelectorAll('.tabpane.active > .screen:not(.under) .vcard').length >= 5", timeout=15000)
    titles = page.evaluate(LIST_TITLES)
    print("   first page, as shown:", titles[:8])
    check("list: the account's order; SX (a Short in the shelf) is not repeated on top",
          titles[:5] == ["T-O1", "T-C1", "T-SX", "T-S9", "T-O2"], str(titles[:6]))
    check("list: nothing of this device's plays", not any(t.startswith("T-LOC") for t in titles), str(titles))
    for _ in range(4):
        page.evaluate("(function(){var s=document.querySelector('.tabpane.active > .screen:not(.under) .scroll.feed'); s.scrollTop = s.scrollHeight;})()")
        page.wait_for_timeout(1200)
    titles = page.evaluate(LIST_TITLES)
    check("list: the next page comes through the continuation, once",
          [c for c in page.evaluate("__fake.calls") if c != "browse"] == ["tok2"]
          and "T-P1" in titles and "T-P2" in titles, str(titles[-3:]) + " calls=" + page.evaluate("__fake.calls.join(',')"))
    to_top()

    print("\n-- the player minimized, expanded, closed (fifteen seconds to wait for each reload)")
    reset(); page.evaluate("__emitMini('min')"); page.wait_for_timeout(400)
    check("minimized: the history is asked again at once", calls() == 1, "requests=%d" % calls())
    page.wait_for_timeout(15800)
    check("minimized: and once more 15 s later", calls() == 2, "requests=%d" % calls())

    reset(); page.evaluate("__emitMini('exp')"); page.wait_for_timeout(600)
    check("expanded: not asked again", calls() == 0, "requests=%d" % calls())

    page.evaluate("document.querySelector('.tabpane.active > .screen:not(.under) .scroll.feed').scrollTop = 400")
    page.wait_for_timeout(300)
    reset(); page.evaluate("__emitMini('min')"); page.wait_for_timeout(15800)
    check("scrolled down: not asked again, neither at once nor 15 s later", calls() == 0, "requests=%d" % calls())
    to_top()

    reset(); page.evaluate("__emitMini('closed')"); page.wait_for_timeout(400)
    check("closed: the history is asked again at once", calls() == 1, "requests=%d" % calls())
    page.wait_for_timeout(15800)
    check("closed: and once more 15 s later", calls() == 2, "requests=%d" % calls())

    print("\n-- a request on its way is not doubled")
    reset(); page.evaluate("__fake.delay = 1500; __emitMini('min'); __emitMini('min')")
    page.wait_for_timeout(400)
    check("two minimizes while the first request is on its way: one request", calls() == 1, "requests=%d" % calls())
    page.wait_for_timeout(1800)
    page.evaluate("__fake.delay = 0")
    page.wait_for_timeout(13200)
    check("... the 15 s request after it is answered is the only other one", calls() == 2, "requests=%d" % calls())

    print("\n-- back on screen after a pushed screen")
    page.evaluate("PT.nav.push(PT.navScreen('x', document.createElement('div'), {}))")
    page.wait_for_timeout(600)
    reset(); page.evaluate("PT.nav.back()"); page.wait_for_timeout(700)
    check("coming back on screen asks again", calls() == 1, "requests=%d" % calls())

    print("\n-- the You tab's shelf follows the player too")
    page.evaluate("PT.nav.popToRoot()"); page.wait_for_timeout(700)
    page.evaluate("__fake.first = { items: [].concat(__fake.mk.A(['NEW1']), __fake.first.items.slice(0, 3)), continuation: null }")
    reset(); page.evaluate("__emitMini('min')"); page.wait_for_timeout(500)
    shelf = page.evaluate(SHELF_TITLES)
    check("shelf: asked when the player is minimized, and it shows the new play", calls() == 1 and shelf[:1] == ["T-NEW1"],
          "requests=%d shelf=%s" % (calls(), shelf[:2]))

    print("\n-- an answer for a previous account is dropped")
    reset(); page.evaluate("__fake.delay = 1500; __emitMini('min')"); page.wait_for_timeout(200)
    page.evaluate("PT.auth.clearLocal()")
    page.wait_for_timeout(2200)
    page.evaluate("__fake.delay = 0")
    shelf = page.evaluate(SHELF_TITLES)
    check("signed out: the shelf shows this device's plays, not the answer that came for the account",
          shelf == ["T-LOC1", "T-LOC2"], str(shelf))

    errs = [e for e in errors]
    check("no script errors in the console", not errs, str(errs[:3]))
    browser.close()

print("\n%d/%d passed" % (sum(results), len(results)))
sys.exit(0 if results and all(results) else 1)
