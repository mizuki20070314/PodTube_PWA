#include "screens/video_menu.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include "core/store_codec.h"
#include "screens/common.h"
#include <memory>

namespace {
enum { M_WATCH = 0, M_WATCH_LATER, M_CHANNEL, M_DOWNLOAD, M_SHARE };
}

VideoMenuScreen::VideoMenuScreen(const pt::net::VideoItem& v) : video(v) {
    sheet.items = {
        i18n::tr(i18n::K_WATCH),
        i18n::tr(i18n::K_WATCH_LATER),
        i18n::tr(i18n::K_OPEN_CHANNEL),
        i18n::tr(i18n::K_DOWNLOAD),
        i18n::tr(i18n::K_SHARE),
    };
    sheet.onSelect = [this](int i) {
        // Only record the choice: this runs inside the sheet's own event code.
        chosen = i;
    };
}

void VideoMenuScreen::onEnter() { app->markDirty(); }
void VideoMenuScreen::onLeave() {}

void VideoMenuScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) {
        // Back leaves the menu at once. Nothing of this screen is used after pop().
        App* a = app;
        a->pop();
        return;
    }
    if (sheet.handleEvent(ev)) app->markDirty();
}

void VideoMenuScreen::tick() {
    if (chosen == -2) return;
    const int i = chosen;
    chosen = -2;
    // Copy what the action needs, then leave the menu. The action runs on the
    // screen that opened the menu, so a pushed screen (watch, channel) is where
    // Back returns to. Nothing of this screen is used after pop().
    const pt::net::VideoItem v = video;
    App* a = app;
    a->pop();
    switch (i) {
        case M_WATCH:
            nav::openVideo(v.id);
            break;
        case M_WATCH_LATER: {
            pt::store::StoreData d = nav::loadStore();
            if (pt::store::watchLaterContains(d, v.id)) {
                pt::store::watchLaterRemove(d, v.id);
                a->toast(i18n::tr(i18n::K_REMOVED));
            } else {
                pt::store::watchLaterAdd(d, v);
                a->toast(i18n::tr(i18n::K_WATCH_LATER_ADDED));
            }
            nav::saveStore(d);
            break;
        }
        case M_CHANNEL:
            if (v.channelId.empty()) a->toast(i18n::tr(i18n::K_UNAVAILABLE));
            else nav::openChannel(v.channelId);
            break;
        case M_DOWNLOAD:
            scr::startDownload(v.id);
            break;
        case M_SHARE:
            a->showModal(i18n::tr(i18n::K_SHARE), "https://youtu.be/" + v.id);
            break;
        default:
            break;
    }
}

void VideoMenuScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_16, video.title, 312), 4, 20,
                    theme::TEXT, &fonts::lgfxJapanGothicP_16);
    sheet.draw(c, 0, 0, 320, ui::kFooterRuleY);   // the sheet stands on the footer rule
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)},
                           {"Enter", i18n::tr(i18n::K_LBL_OK)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
