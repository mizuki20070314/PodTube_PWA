#include "screens/watch_later.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/account.h"
#include "core/store_codec.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include <memory>
#include <algorithm>

namespace {
constexpr int kRowH = 26;   // title 12 px + channel 14 px
constexpr int kFirstY = 40;
constexpr int kRowsPerPage = (ui::kFooterRuleY - kFirstY) / kRowH;  // 7 rows above the footer rule
}

void WatchLaterScreen::rebuild() {
    rows.clear();
    pt::store::StoreData d = nav::loadStore();
    for (auto& v : d.watchLater) {
        Row r; r.id = v.id; r.title = v.title; r.channel = v.channelName;
        rows.push_back(r);
    }
    if (sel >= (int)rows.size()) sel = rows.empty() ? 0 : (int)rows.size() - 1;
    if (sel < 0) sel = 0;
    keepSelVisible();
    app->markDirty();
}

void WatchLaterScreen::keepSelVisible() {
    if (sel < firstRow) firstRow = sel;
    if (sel >= firstRow + kRowsPerPage) firstRow = sel - kRowsPerPage + 1;
    if (firstRow < 0) firstRow = 0;
}

void WatchLaterScreen::loadAccount() {
    if (!account::signedIn()) return;
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    wd.start();
    app->setBusy(true);
    reqId = net::Api::acctBrowse("VLWL", [this](net::Result<pt::net::FeedPage> r) {
        reqId = 0;
        wd.stop();
        app->setBusy(false);
        if (r.ok) {
            std::vector<std::string> have;
            for (auto& row : rows) have.push_back(row.id);
            for (auto& it : r.value.items) {
                if (it.type != pt::net::FeedItemType::Video) continue;
                auto& v = it.video;
                if (std::find(have.begin(), have.end(), v.id) != have.end()) continue;
                Row row; row.id = v.id; row.title = v.title; row.channel = v.channelName;
                rows.push_back(row); have.push_back(v.id);
            }
        }
        // On failure the local list stays; an empty list shows the empty text.
        app->markDirty();
    });
}

void WatchLaterScreen::onEnter() {
    if (started) return;
    started = true;
    rebuild();
    loadAccount();
}

void WatchLaterScreen::onLeave() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    wd.stop();
    app->setBusy(false);
}

// Coming back: keep the rows and the selection.
void WatchLaterScreen::onResume() { app->markDirty(); }

void WatchLaterScreen::tick() {
    if (reqId && wd.expired()) {
        net::Api::cancel(reqId);
        reqId = 0;
        wd.stop();
        app->setBusy(false);
        app->markDirty();
    }
}

void WatchLaterScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'd')) {
            if (sel >= 0 && sel < (int)rows.size()) {
                pt::store::StoreData d = nav::loadStore();
                pt::store::watchLaterRemove(d, rows[sel].id);
                nav::saveStore(d);
                rebuild();
            }
            return;
        }
        if (scr::isLetter(ev, 'r')) {
            rebuild();
            if (reqId) { net::Api::cancel(reqId); reqId = 0; }
            loadAccount();
            app->markDirty();
            return;
        }
        nav::handleGlobal(ev);
        return;
    }
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_DOWN) { if (sel + 1 < (int)rows.size()) ++sel; keepSelVisible(); app->markDirty(); return; }
        if (ev.key == InputEvent::K_UP) { if (sel > 0) --sel; keepSelVisible(); app->markDirty(); return; }
        if (scr::isOk(ev)) {
            if (sel >= 0 && sel < (int)rows.size()) nav::openVideo(rows[sel].id);
            return;
        }
    }
    app->markDirty();
}

void WatchLaterScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::titleFont(c); c.setTextColor(theme::TEXT);
    c.setCursor(8, 20); c.print(i18n::tr(i18n::K_WATCH_LATER));
    theme::bodyFont(c);
    if (rows.empty()) {
        if (reqId) scr::drawLoading(c, 8, 40);
        else theme::drawText(c, i18n::tr(i18n::K_EMPTY_WATCHLATER), 8, 40, theme::META, &fonts::lgfxJapanGothicP_12);
    } else {
        int y = kFirstY;
        for (int k = 0; k < kRowsPerPage && firstRow + k < (int)rows.size(); ++k) {
            int i = firstRow + k;
            const bool focused = (i == sel);
            if (focused) c.fillRoundRect(4, y - 2, 312, kRowH, 4, theme::FOCUS);
            theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, rows[i].title, 300),
                            8, y, focused ? theme::ACCENT : theme::TEXT, &fonts::lgfxJapanGothicP_12);
            theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, rows[i].channel, 300),
                            8, y + 12, theme::META, &fonts::lgfxJapanGothicP_12);
            y += kRowH;
        }
    }
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_PLAY)},
                           {"D", i18n::tr(i18n::K_LBL_DELETE)}, {"R", i18n::tr(i18n::K_LBL_REFRESH)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
