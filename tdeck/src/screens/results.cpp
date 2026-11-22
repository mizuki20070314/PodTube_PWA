#include "screens/results.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include <memory>

ResultsScreen::ResultsScreen(const std::string& q) : query(q) {
    sheet.items = { i18n::tr(i18n::K_SORT), i18n::tr(i18n::K_DATE), i18n::tr(i18n::K_TYPE), i18n::tr(i18n::K_DURATION) };
    sheet.onSelect = [this](int i) {
        showFilters = false;
        if (i >= 0) applyFilters();
        app->markDirty();
    };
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

void ResultsScreen::onEnter() {
    if (!started) {
        started = true;
        load();
    }
}

void ResultsScreen::onLeave() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    wd.stop();
    app->setBusy(false);
}

void ResultsScreen::onResume() { app->markDirty(); }

// First page of the search (new query or new filters).
void ResultsScreen::load() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    loading = true;
    feed.loading = true;
    feed.clearError();
    app->setBusy(true);
    wd.start();
    reqId = net::Api::search(query, filters, [this](net::Result<pt::net::FeedPage> r) {
        reqId = 0;
        loading = false;
        feed.loading = false;
        wd.stop();
        app->setBusy(false);
        if (!r.ok) feed.setError(r.error);
        else feed.setPage(r.value, true);
        app->markDirty();
    });
}

// The next page: the continuation token of the previous page, appended.
void ResultsScreen::loadMore() {
    if (moreReqId || reqId || feed.continuation.empty()) return;
    moreReqId = net::Api::continuation(feed.continuation, feed.endpoint, [this](net::Result<pt::net::FeedPage> r) {
        moreReqId = 0;
        if (r.ok) feed.appendPage(r.value);
        app->markDirty();
    });
}

void ResultsScreen::applyFilters() {
    feed.clear();
    load();
}

void ResultsScreen::onEvent(const InputEvent& ev) {
    if (showFilters) {
        // The filter sheet takes the keys first; Back closes it (-1).
        if (sheet.handleEvent(ev)) { app->markDirty(); return; }
    }
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'f')) {
            showFilters = !showFilters;
            app->markDirty();
            return;
        }
        if (scr::isLetter(ev, 'r')) {
            feed.clear();
            load();
            app->markDirty();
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

void ResultsScreen::tick() {
    if (loading && wd.expired()) {
        if (reqId) { net::Api::cancel(reqId); reqId = 0; }
        loading = false;
        feed.loading = false;
        app->setBusy(false);
        feed.setError(scr::timeoutError());
        app->markDirty();
    }
}

void ResultsScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::titleFont(c);
    c.setTextColor(theme::TEXT);
    c.setCursor(4, 20);
    c.print(i18n::tr(i18n::K_RESULTS));
    theme::bodyFont(c);
    c.setTextColor(theme::META);
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, query, 214), 90, 22,
                    theme::META, &fonts::lgfxJapanGothicP_12);
    feed.draw(c, 0, 40, 320, ui::kFooterRuleY - 40);
    if (showFilters) sheet.draw(c, 0, 0, 320, ui::kFooterRuleY);   // the sheet stands on the footer rule
    if (showFilters) {
        ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_OK)},
                               {"Back", i18n::tr(i18n::K_LBL_CLOSE)}});
    } else {
        ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_OPEN)},
                               {"M", i18n::tr(i18n::K_LBL_MENU)}, {"F", i18n::tr(i18n::K_LBL_FILTER)},
                               {"Back", i18n::tr(i18n::K_LBL_BACK)}});
    }
}
