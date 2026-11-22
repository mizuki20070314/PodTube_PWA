#include "screens/playlist.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include <memory>

PlaylistScreen::PlaylistScreen(const std::string& id) : playlistId(id) {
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

void PlaylistScreen::onEnter() {
    if (!started) {
        started = true;
        load();
    }
}

void PlaylistScreen::onLeave() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    wd.stop();
    app->setBusy(false);
}

void PlaylistScreen::onResume() { app->markDirty(); }

void PlaylistScreen::load() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    loading = true;
    error = false;
    feed.loading = true;
    app->setBusy(true);
    wd.start();
    reqId = net::Api::playlist(playlistId, [this](net::Result<pt::net::PlaylistInfo> r) {
        reqId = 0;
        loading = false;
        feed.loading = false;
        wd.stop();
        app->setBusy(false);
        if (!r.ok) {
            error = true;
            errorMsg = scr::errorText(r.error);
            botcheck = r.error.code == "botcheck";
        } else {
            info = r.value;
            loaded = true;
            feed.clear();
            feed.appendPage(info.firstPage);
        }
        app->markDirty();
    });
}

void PlaylistScreen::loadMore() {
    if (moreReqId || reqId || feed.continuation.empty()) return;
    moreReqId = net::Api::continuation(feed.continuation, feed.endpoint, [this](net::Result<pt::net::FeedPage> r) {
        moreReqId = 0;
        if (r.ok) feed.appendPage(r.value);
        app->markDirty();
    });
}

void PlaylistScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'r')) {
            feed.clear();
            load();
            app->markDirty();
            return;
        }
        if (scr::isLetter(ev, 'a')) {
            // play all: first video, with the playlist as the queue
            if (!feed.items.empty() && feed.items[0].type == pt::net::FeedItemType::Video) {
                nav::openVideo(feed.items[0].video.id, playlistId);
            }
            return;
        }
        // 'm' on a video row opens its video menu (FeedList::handleEvent does it).
        if (feed.handleEvent(ev)) { app->markDirty(); return; }
        nav::handleGlobal(ev);
        return;
    }
    feed.handleEvent(ev);
    app->markDirty();
}

void PlaylistScreen::tick() {
    if (loading && wd.expired()) {
        if (reqId) { net::Api::cancel(reqId); reqId = 0; }
        loading = false;
        feed.loading = false;
        wd.stop();
        app->setBusy(false);
        if (!loaded) {
            error = true;
            errorMsg = i18n::tr(i18n::K_TIMEOUT);
            botcheck = false;
        }
        app->markDirty();
    }
}

void PlaylistScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    if (!loaded) {
        if (loading) {
            scr::drawLoading(c, 8, 40);
            ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
        } else {
            if (error) {
                scr::drawErrorView(c, 0, 40, 320, errorMsg, botcheck);
                ui::drawFooterHint(c, {{"R", i18n::tr(i18n::K_LBL_RETRY)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
            } else {
                ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
            }
        }
        return;
    }
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_16, info.title, 312), 4, 20,
                    theme::TEXT, &fonts::lgfxJapanGothicP_16);
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, info.owner, 190), 4, 36,
                    theme::META, &fonts::lgfxJapanGothicP_12);
    for (size_t i = 0; i < info.stats.size() && i < 2; ++i) {
        theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, info.stats[i], 190), 4,
                        50 + (int)i * 12, theme::META, &fonts::lgfxJapanGothicP_12);
    }
    ui::drawKeyHints(c, 36, {{"A", i18n::tr(i18n::K_PLAY_ALL)}}, 200, 112);
    feed.draw(c, 0, 80, 320, ui::kFooterRuleY - 80);
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_OPEN)},
                           {"A", i18n::tr(i18n::K_LBL_PLAY_ALL)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
