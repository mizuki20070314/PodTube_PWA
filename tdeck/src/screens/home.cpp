#include "screens/home.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/wifi_mgr.h"
#include "core/log.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include "core/store_codec.h"
#include <memory>

HomeScreen::HomeScreen() {
    chips = { "すべて", "音楽", "ゲーム", "ニュース", "ライブ" };
    // map to i18n-ish labels (use strings)
    chips[0] = i18n::tr(i18n::K_ALL);
    chips[1] = i18n::tr(i18n::K_MUSIC);
    chips[2] = i18n::tr(i18n::K_GAMING);
    chips[3] = i18n::tr(i18n::K_NEWS);
    chips[4] = i18n::tr(i18n::K_LIVE);
    feed.cb.onVideo = [](const pt::net::VideoItem& v) { nav::openVideo(v.id); };
    feed.cb.onChannel = [](const pt::net::ChannelItem& c) { nav::openChannel(c.id); };
    feed.cb.onPlaylist = [](const pt::net::PlaylistItem& p) { nav::openPlaylist(p.id); };
    feed.cb.onShorts = [](const std::vector<pt::net::VideoItem>& vs, int i) {
        std::vector<std::string> ids;
        for (auto& v : vs) ids.push_back(v.id);
        nav::openShorts(ids, i);
    };
    feed.cb.onMenu = [](const pt::net::VideoItem& v) { nav::videoMenu(v); };
    feed.onLoadMore = [this]() { loadMore(); };
}

void HomeScreen::onEnter() {
    // The first entry loads the feed. Coming back from a video (onResume)
    // keeps the list and the focus.
    if (!started) {
        started = true;
        load(false);
    }
}

void HomeScreen::onLeave() {
    if (homeReqId) { net::Api::cancel(homeReqId); homeReqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    waitingForWifi = false;
    loading = false;
    wd.stop();
    moreWd.stop();
    app->setBusy(false);
}

void HomeScreen::onResume() { app->markDirty(); }

void HomeScreen::load(bool fresh) {
    // Cancel any older request so a stale callback cannot overwrite a fresh
    // result (or re-install an old error after 'r' retried successfully).
    if (homeReqId) { net::Api::cancel(homeReqId); homeReqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    moreWd.stop();

    // Wi-Fi association is asynchronous: wifi_mgr::init() sets STA mode and
    // starts the first WiFi.begin() immediately, but the link is not up yet
    // when this screen loads. Issuing the request here during setup() used to
    // produce ApiError{"offline"} immediately.
    // Wait (busy) until the link is actually up instead of caching that error.
    if (!wifi_mgr::connected()) {
        waitingForWifi = true;
        waitingSince = millis();
        lastWifiPoll = 0;
        loading = true;
        feed.loading = false;
        feed.clearError();
        app->setBusy(true);
        app->markDirty();
        LOGI("Home: waiting for Wi-Fi (fresh=%d)", (int)fresh);
        return;
    }
    waitingForWifi = false;
    loading = true;
    feed.loading = true;
    feed.clearError();
    app->setBusy(true);
    wd.start();
    LOGI("Home: fetch fresh=%d chip=%d", (int)fresh, chipSel);
    // seen ids
    std::vector<std::string> seen;
    pt::store::StoreData d = nav::loadStore();
    for (auto& h : d.history) seen.push_back(h.id);
    if (chipSel == 0) {
        homeReqId = net::Api::home(seen, fresh, [this](net::Result<pt::net::FeedPage> r) {
            homeReqId = 0;
            loading = false;
            feed.loading = false;
            wd.stop();
            app->setBusy(false);
            if (!r.ok) {
                LOGE("Home: home error code=%s msg=%s", r.error.code.c_str(),
                     r.error.message.c_str());
                feed.setError(r.error);
            } else {
                LOGI("Home: home ok items=%u", (unsigned)r.value.items.size());
                feed.setPage(r.value, true);
            }
            app->markDirty();
        });
    } else {
        std::string q = chips[chipSel];
        net::SearchFilters f; f.kind = 1;
        homeReqId = net::Api::search(q, f, [this](net::Result<pt::net::FeedPage> r) {
            homeReqId = 0;
            loading = false;
            feed.loading = false;
            wd.stop();
            app->setBusy(false);
            if (!r.ok) {
                LOGE("Home: search error code=%s msg=%s", r.error.code.c_str(),
                     r.error.message.c_str());
                feed.setError(r.error);
            } else {
                LOGI("Home: search ok items=%u", (unsigned)r.value.items.size());
                feed.setPage(r.value, true);
            }
            app->markDirty();
        });
    }
}

// The next page of the same feed: the continuation token, appended to the list.
void HomeScreen::loadMore() {
    if (moreReqId || homeReqId || feed.continuation.empty()) return;
    moreWd.start();
    moreReqId = net::Api::continuation(feed.continuation, feed.endpoint,
                                       [this](net::Result<pt::net::FeedPage> r) {
        moreReqId = 0;
        moreWd.stop();
        if (r.ok) feed.appendPage(r.value);
        // On failure keep the rows and the token: the next scroll to the end retries.
        app->markDirty();
    });
    app->markDirty();
}

void HomeScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }  // root: no-op
    // 'r' is a global retry shortcut on this screen. Handle it before the
    // global navigation shortcuts so it can never be swallowed by a screen
    // pushed above us, and always start a brand-new fetch.
    if (scr::isLetter(ev, 'r')) {
        LOGI("Home: 'r' retry");
        load(true);
        app->markDirty();
        return;
    }
    if (nav::handleGlobal(ev)) return;
    if (zone == 0) {
        if (ev.type == InputEvent::Key) {
            if (ev.key == InputEvent::K_LEFT) { if (chipSel > 0) --chipSel; app->markDirty(); return; }
            if (ev.key == InputEvent::K_RIGHT) { if (chipSel < (int)chips.size()-1) ++chipSel; app->markDirty(); return; }
            if (ev.key == InputEvent::K_DOWN) { zone = 1; app->markDirty(); return; }
            if (scr::isOk(ev)) {
                load(true);
                zone = 1;
                app->markDirty();
                return;
            }
        }
        return;
    }
    if (ev.type == InputEvent::Key && ev.key == InputEvent::K_UP) {
        // if at top, go to chips
        if (feed.focusIndex == 0 && feed.scrollOffset == 0) { zone = 0; app->markDirty(); return; }
    }
    feed.handleEvent(ev);
    app->markDirty();
}

void HomeScreen::tick() {
    if (waitingForWifi) {
        if (millis() - lastWifiPoll >= 500) {
            lastWifiPoll = millis();
            if (wifi_mgr::connected()) {
                LOGI("Home: Wi-Fi ready, fetching");
                load(true);
                return;
            }
            // Don't spin forever on a dead link: after 20 s show a retryable error.
            if (millis() - waitingSince > scr::Watchdog::kLimitMs) {
                waitingForWifi = false;
                loading = false;
                app->setBusy(false);
                feed.setError(scr::timeoutError());
                app->markDirty();
            }
        }
        return;
    }
    if (loading && wd.expired()) {
        // The request did not come back in time: cancel it and show the retry view.
        if (homeReqId) { net::Api::cancel(homeReqId); homeReqId = 0; }
        wd.stop();
        loading = false;
        feed.loading = false;
        app->setBusy(false);
        feed.setError(scr::timeoutError());
        app->markDirty();
    }
    if (moreReqId && moreWd.expired()) {
        net::Api::cancel(moreReqId);
        moreReqId = 0;
        moreWd.stop();
        app->markDirty();
    }
}

void HomeScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    // Reserve the top 16 px for the status bar (App draws it after us).
    theme::bodyFont(c);
    int cx = 4;
    for (size_t i = 0; i < chips.size(); ++i) {
        int tw = c.textWidth(chips[i].c_str()) + 12;
        // Only the focused chip gets the accent background (with black text).
        // Every other chip is dark SURFACE with light text. Deriving both
        // colours from one `selected` flag means no chip can inherit ACCENT
        // from a previous frame's draw state.
        bool selected = ((int)i == chipSel && zone == 0);
        uint16_t bg = selected ? theme::ACCENT : theme::SURFACE;
        uint16_t fg = selected ? theme::BLACK : theme::TEXT;
        c.fillRoundRect(cx, 18, tw, 14, 4, bg);
        theme::drawText(c, chips[i], cx + 6, 20, fg, &fonts::lgfxJapanGothicP_12);
        cx += tw + 4;
    }
    // One status line at a time. The feed writes its own loading / empty text only when it
    // has neither rows nor an error, so that case is drawn here, once, and never on top of
    // the Wi-Fi wait.
    if (feed.items.empty() && !feed.error) {
        const char* msg = waitingForWifi ? i18n::tr(i18n::K_WAITING_WIFI)
                        : (loading ? i18n::tr(i18n::K_LOADING) : i18n::tr(i18n::K_EMPTY));
        theme::drawText(c, msg, 8, 56, theme::META, &fonts::lgfxJapanGothicP_12);
    } else {
        feed.draw(c, 0, 36, 320, ui::kFooterRuleY - 36);
    }
    if (zone == 0) {
        ui::drawFooterHint(c, {{"←→", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_LOAD)},
                               {"↓", i18n::tr(i18n::K_LBL_LIST)}, {"S", i18n::tr(i18n::K_LBL_SEARCH)},
                               {"L", i18n::tr(i18n::K_LBL_LIBRARY)}});
    } else {
        ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_PLAY)},
                               {"M", i18n::tr(i18n::K_LBL_MENU)}, {"S", i18n::tr(i18n::K_LBL_SEARCH)},
                               {"L", i18n::tr(i18n::K_LBL_LIBRARY)}});
    }
}
