#include "screens/subs_feed.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/account.h"
#include "core/store_codec.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include "net/models.h"
#include <memory>

void SubsFeedScreen::stopAll() {
    if (chanReqId) { net::Api::cancel(chanReqId); chanReqId = 0; }
    if (chanReqId2) { net::Api::cancel(chanReqId2); chanReqId2 = 0; }
    if (feedReqId) { net::Api::cancel(feedReqId); feedReqId = 0; }
    wd.stop();
    loading = false;
    feed.loading = false;
    app->setBusy(false);
}

void SubsFeedScreen::load() {
    stopAll();
    loading = true;
    feed.loading = true;
    feed.clearError();
    app->setBusy(true);
    wd.start();
    if (account::signedIn()) {
        chanReqId = net::Api::acctSubscriptions([this](net::Result<std::vector<pt::net::ChannelItem>> r) {
            chanReqId = 0;
            std::vector<pt::net::ChannelItem> chans;
            if (r.ok) chans = r.value;
            // if empty try channels
            if (chans.empty()) {
                chanReqId2 = net::Api::acctChannels([this](net::Result<std::vector<pt::net::ChannelItem>> r2) {
                    chanReqId2 = 0;
                    std::vector<pt::net::ChannelItem> ch;
                    if (r2.ok) ch = r2.value;
                    doLoad(ch);
                });
            } else {
                doLoad(chans);
            }
        });
        return;
    }
    std::vector<pt::net::ChannelItem> chans;
    pt::store::StoreData d = nav::loadStore();
    for (auto& s : d.subscriptions) {
        pt::net::ChannelItem c; c.id = s.channelId; c.name = s.name; c.avatar = s.avatar;
        chans.push_back(c);
    }
    doLoad(chans);
}

void SubsFeedScreen::doLoad(const std::vector<pt::net::ChannelItem>& chans) {
    // chunk into 40
    std::vector<pt::net::ChannelItem> chunk;
    for (size_t i = 0; i < chans.size() && i < 40; ++i) chunk.push_back(chans[i]);
    if (chunk.empty()) {
        wd.stop();
        loading = false;
        feed.loading = false;
        app->setBusy(false);
        pt::net::FeedPage empty;
        feed.setPage(empty, true);
        app->markDirty();
        return;
    }
    feedReqId = net::Api::subsFeed(chunk, [this](net::Result<pt::net::FeedPage> r) {
        feedReqId = 0;
        wd.stop();
        loading = false;
        feed.loading = false;
        app->setBusy(false);
        if (!r.ok) feed.setError(r.error);
        else feed.setPage(r.value, true);
        app->markDirty();
    });
}

void SubsFeedScreen::onEnter() {
    if (started) return;
    started = true;
    feed.cb.onVideo = [](const pt::net::VideoItem& v) { nav::openVideo(v.id); };
    feed.cb.onChannel = [](const pt::net::ChannelItem& c) { nav::openChannel(c.id); };
    feed.cb.onMenu = [](const pt::net::VideoItem& v) { nav::videoMenu(v); };
    load();
}

void SubsFeedScreen::onLeave() {
    stopAll();
}

void SubsFeedScreen::onResume() { app->markDirty(); }

void SubsFeedScreen::tick() {
    if (loading && wd.expired()) {
        stopAll();
        feed.setError(scr::timeoutError());
        app->markDirty();
    }
}

void SubsFeedScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'r')) { load(); app->markDirty(); return; }
        // 'm' on a video row opens its video menu (FeedList::handleEvent does it).
        if (feed.handleEvent(ev)) { app->markDirty(); return; }
        nav::handleGlobal(ev);
        return;
    }
    feed.handleEvent(ev);
    app->markDirty();
}

void SubsFeedScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::bodyFont(c);
    theme::drawText(c, i18n::tr(i18n::K_SUBS_FEED), 8, 20, theme::META, &fonts::lgfxJapanGothicP_12);
    feed.draw(c, 0, 36, 320, ui::kFooterRuleY - 36);
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_PLAY)},
                           {"M", i18n::tr(i18n::K_LBL_MENU)}, {"R", i18n::tr(i18n::K_LBL_REFRESH)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
