#include "screens/shorts.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include <algorithm>
#include <memory>

ShortsScreen::ShortsScreen(const std::vector<std::string>& ids_, int index_) : ids(ids_), index(index_) {
    if (index < 0) index = 0;
    if (index >= (int)ids.size() && !ids.empty()) index = (int)ids.size() - 1;
}

void ShortsScreen::onEnter() {
    loadCurrent();
}

void ShortsScreen::onLeave() {
    cancelCurrent();
    if (seqReqId) {
        net::Api::cancel(seqReqId);
        seqReqId = 0;
    }
    wd.stop();
    player::Player::instance().setVideoVisible(false);
    player::Player::instance().stop();
    app->setNowPlaying("");
    app->setBusy(false);
}

void ShortsScreen::onPause() {
    covered = true;
    applyVideoLayer();
}

void ShortsScreen::onResume() {
    covered = false;
    applyVideoLayer();
    app->markDirty();
}

void ShortsScreen::cancelCurrent() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    if (playReqId) { net::Api::cancel(playReqId); playReqId = 0; }
}

// The picture is drawn by the player only while a stream runs and nothing covers the screen.
void ShortsScreen::applyVideoLayer() {
    const bool show = playStarted && !covered && !loading && !error;
    player::Player::instance().setVideoVisible(show);
}

void ShortsScreen::fail(const std::string& msg, bool bot) {
    loading = false;
    error = true;
    errorMsg = msg;
    botcheck = bot;
    wd.stop();
    app->setBusy(false);
    applyVideoLayer();
    app->markDirty();
}

void ShortsScreen::loadCurrent() {
    if (ids.empty() || index < 0 || index >= (int)ids.size()) return;
    // A new short replaces the old request: its answers must not start a player later.
    cancelCurrent();
    loading = true;
    error = false;
    botcheck = false;
    errorMsg.clear();
    playStarted = false;
    applyVideoLayer();
    app->setBusy(true);
    wd.start();
    const std::string vid = ids[index];
    reqId = net::Api::reelItem(vid, [this, vid](net::Result<pt::net::VideoItem> r) {
        reqId = 0;
        if (!r.ok) {
            fail(scr::errorText(r.error), r.error.code == "botcheck");
            return;
        }
        current = r.value;
        if (current.id.empty()) current.id = vid;
        playReqId = net::Api::play(current.id, [this](net::Result<pt::net::PlayInfo> r2) {
            playReqId = 0;
            if (!r2.ok) {
                fail(scr::errorText(r2.error), r2.error.code == "botcheck");
                return;
            }
            if (!player::Player::instance().open(current.id, r2.value, 0, player::PlayerMode::Video)) {
                // Not started: the error view offers a retry ('r' loads the short again).
                fail(scr::playFailedText(), false);
                return;
            }
            playStarted = true;
            loading = false;
            wd.stop();
            app->setBusy(false);
            app->setNowPlaying(r2.value.title);
            applyVideoLayer();
            app->markDirty();
        });
    });
}

void ShortsScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) {
        app->pop();
        return;
    }
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_UP) {
            if (index > 0) { --index; loadCurrent(); }
            app->markDirty();
            return;
        }
        if (ev.key == InputEvent::K_DOWN) {
            if (index + 1 < (int)ids.size()) {
                ++index;
                loadCurrent();
            } else if (!seqReqId) {
                seqReqId = net::Api::reelSeq("", [this](net::Result<std::vector<std::string>> r) {
                    seqReqId = 0;
                    if (!r.ok) return;
                    for (auto& s : r.value) ids.push_back(s);
                    if (index + 1 < (int)ids.size()) {
                        ++index;
                        loadCurrent();
                    }
                    app->markDirty();
                });
            }
            app->markDirty();
            return;
        }
        if (scr::isOk(ev) || ev.key == InputEvent::K_SPACE) {
            if (playStarted) player::Player::instance().toggle();
            app->markDirty();
            return;
        }
        return;
    }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'r')) { loadCurrent(); return; }
        nav::handleGlobal(ev);
    }
}

void ShortsScreen::tick() {
    if (loading && wd.expired()) {
        cancelCurrent();
        fail(i18n::tr(i18n::K_TIMEOUT), false);
    }
}

void ShortsScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    if (loading) {
        scr::drawLoading(c, 8, 40);
    } else if (error) {
        scr::drawErrorView(c, 0, 40, 320, errorMsg, botcheck);
    } else {
        // Only drawn when the picture is not on the LCD (the player owns it otherwise).
        theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_16, current.title, 312), 4, 20,
                        theme::TEXT, &fonts::lgfxJapanGothicP_16);
        theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, current.channelName, 260), 4, 204,
                        theme::META, &fonts::lgfxJapanGothicP_12);
        theme::drawText(c, std::to_string(index + 1), 280, 204, theme::META, &fonts::lgfxJapanGothicP_12);
    }
    // Up/Down move between shorts, so the hint is the same while loading; an error names the retry.
    if (error) {
        ui::drawFooterHint(c, {{"R", i18n::tr(i18n::K_LBL_RETRY)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
    } else {
        ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_PREV_NEXT)}, {"Enter", i18n::tr(i18n::K_LBL_PAUSE)},
                               {"Back", i18n::tr(i18n::K_LBL_BACK)}});
    }
}
