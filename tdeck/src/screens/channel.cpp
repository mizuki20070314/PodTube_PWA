#include "screens/channel.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include <memory>

ChannelScreen::ChannelScreen(const std::string& id) : channelId(id) {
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

void ChannelScreen::onEnter() {
    if (!started) {
        started = true;
        loadChannel();
    }
}

void ChannelScreen::onLeave() {
    if (channelReqId) { net::Api::cancel(channelReqId); channelReqId = 0; }
    if (tabReqId) { net::Api::cancel(tabReqId); tabReqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    wd.stop();
    app->setBusy(false);
}

void ChannelScreen::onResume() { app->markDirty(); }

void ChannelScreen::loadChannel() {
    if (channelReqId) { net::Api::cancel(channelReqId); channelReqId = 0; }
    if (tabReqId) { net::Api::cancel(tabReqId); tabReqId = 0; }
    loading = true;
    error = false;
    app->setBusy(true);
    wd.start();
    channelReqId = net::Api::channel(channelId, [this](net::Result<pt::net::ChannelInfo> r) {
        channelReqId = 0;
        loading = false;
        wd.stop();
        app->setBusy(false);
        if (!r.ok) {
            error = true;
            errorMsg = scr::errorText(r.error);
            botcheck = r.error.code == "botcheck";
        } else {
            info = r.value;
            loaded = true;
            error = false;
            tabSel = 0;
            feed.clear();
            feed.appendPage(info.firstPage);
        }
        app->markDirty();
    });
}

void ChannelScreen::loadTab(int i) {
    if (!loaded || i < 0 || i >= (int)info.tabs.size()) return;
    if (tabReqId) { net::Api::cancel(tabReqId); tabReqId = 0; }
    if (moreReqId) { net::Api::cancel(moreReqId); moreReqId = 0; }
    std::string params = info.tabs[i].params;
    tabSel = i;
    if (params.empty()) {
        // use firstPage already
        loading = false;
        wd.stop();
        app->setBusy(false);
        feed.clear();
        feed.appendPage(info.firstPage);
        app->markDirty();
        return;
    }
    loading = true;
    feed.clear();
    feed.loading = true;
    app->setBusy(true);
    wd.start();
    tabReqId = net::Api::channelTab(channelId, params, [this](net::Result<pt::net::FeedPage> r) {
        tabReqId = 0;
        loading = false;
        feed.loading = false;
        wd.stop();
        app->setBusy(false);
        if (!r.ok) feed.setError(r.error);
        else { feed.clear(); feed.appendPage(r.value); }
        app->markDirty();
    });
}

// Next page of the current tab: appended, the focus stays where it is.
void ChannelScreen::loadMore() {
    if (moreReqId || tabReqId || feed.continuation.empty()) return;
    moreReqId = net::Api::continuation(feed.continuation, feed.endpoint, [this](net::Result<pt::net::FeedPage> r) {
        moreReqId = 0;
        if (r.ok) feed.appendPage(r.value);
        app->markDirty();
    });
}

void ChannelScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'r')) { loadChannel(); app->markDirty(); return; }
        // 'm' on a video row opens its video menu (FeedList::handleEvent does it).
        if (feed.handleEvent(ev)) { app->markDirty(); return; }
        nav::handleGlobal(ev);
        return;
    }
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_LEFT) { if (tabSel > 0) loadTab(tabSel - 1); app->markDirty(); return; }
        if (ev.key == InputEvent::K_RIGHT) { if (tabSel < (int)info.tabs.size() - 1) loadTab(tabSel + 1); app->markDirty(); return; }
    }
    feed.handleEvent(ev);
    app->markDirty();
}

void ChannelScreen::tick() {
    if (loading && wd.expired()) {
        if (channelReqId) { net::Api::cancel(channelReqId); channelReqId = 0; }
        if (tabReqId) { net::Api::cancel(tabReqId); tabReqId = 0; }
        loading = false;
        wd.stop();
        app->setBusy(false);
        if (!loaded) {
            error = true;
            errorMsg = i18n::tr(i18n::K_TIMEOUT);
            botcheck = false;
        } else {
            feed.setError(scr::timeoutError());
        }
        app->markDirty();
    }
}

void ChannelScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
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
    // header
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_16, info.name, 312), 4, 20,
                    theme::TEXT, &fonts::lgfxJapanGothicP_16);
    // Server text everywhere below: filtered and fitted by theme::drawText / fitText.
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, info.handle, 312), 4, 36,
                    theme::META, &fonts::lgfxJapanGothicP_12);
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, info.subscribers, 312), 4, 50,
                    theme::META, &fonts::lgfxJapanGothicP_12);
    // tabs
    int tx = 4;
    for (size_t i = 0; i < info.tabs.size(); ++i) {
        const std::string t = theme::fitText(c, &fonts::lgfxJapanGothicP_12, info.tabs[i].title, 120);
        theme::bodyFont(c);
        const int tw = c.textWidth(t.c_str()) + 8;
        const uint16_t col = ((int)i == tabSel) ? theme::ACCENT : theme::META;
        theme::drawText(c, t, tx, 66, col, &fonts::lgfxJapanGothicP_12);
        tx += tw + 4;
    }
    feed.draw(c, 0, 82, 320, ui::kFooterRuleY - 82);  // shows its own loading / error / empty text
    ui::drawFooterHint(c, {{"←→", i18n::tr(i18n::K_LBL_TAB)}, {"Enter", i18n::tr(i18n::K_LBL_OPEN)},
                           {"R", i18n::tr(i18n::K_LBL_RELOAD)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
