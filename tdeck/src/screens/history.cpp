#include "screens/history.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/account.h"
#include "core/store_codec.h"
#include "core/settings.h"
#include "core/historymerge.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "ui/widgets.h"
#include "net/api.h"
#include "net/thumbs.h"
#include <memory>
#include <algorithm>
#include <map>

namespace {
constexpr int kRowH = 44;        // thumbnail 36 px, progress bar under it, one px gap
constexpr int kFirstY = 42;      // top of the first row (the title line is above it)
constexpr int kRowsPerPage = (ui::kFooterRuleY - kFirstY) / kRowH;  // 4 rows, the last ends at y 217
constexpr int kThumbW = 64;
constexpr int kThumbH = 36;
constexpr int kTextX = 80;       // title and channel start right of the thumbnail
constexpr int kTextW = 232;      // up to the right margin

// Delay after the n-th consecutive failure of one thumbnail: 5, 10, 20, 40, then 60 s.
uint32_t thumbBackoffMs(uint8_t failures) {
    uint32_t shift = failures > 1 ? (uint32_t)(failures - 1) : 0u;
    if (shift > 4) shift = 4;
    const uint32_t ms = 5000u << shift;
    return ms > 60000u ? 60000u : ms;
}

// The same image the feed lists use: the video's thumbnail, else its default image.
std::string thumbUrlFor(const std::string& id, const std::string& thumbnail) {
    if (!thumbnail.empty()) return thumbnail;
    if (id.empty()) return std::string();
    return "https://i.ytimg.com/vi/" + id + "/mqdefault.jpg";
}
} // namespace

// The thumbnail of one row. The pixels are pinned while the slot lives. The destructor
// cancels a pending request, so a row that is removed leaves nothing behind in net::thumbs.
struct HistoryScreen::ThumbSlot {
    uint16_t* px = nullptr;
    int w = 0, h = 0;
    uint32_t req = 0;           // live request id, 0 = none
    bool requested = false;
    uint32_t retryAt = 0;       // millis() before which a failed slot is not requested again
    uint8_t failures = 0;       // consecutive failures (drives the backoff)
    ~ThumbSlot() {
        if (req) net::thumbs::cancel(req);
        if (px) net::thumbs::unpin(px);
    }
};

// Local history (signed out). Signed in, the rows come from the account list merged with local positions.
void HistoryScreen::refreshLocal() {
    if (!account::signedIn()) {
        rows.clear();
        pt::store::StoreData d = nav::loadStore();
        for (auto& h : d.history) {
            Row r;
            r.id = h.id; r.title = h.title; r.channel = h.channel; r.channelId = h.channelId;
            r.thumbUrl = thumbUrlFor(h.id, std::string());
            r.dur = h.durationSec; r.pos = h.positionSec; r.fromAccount = false;
            rows.push_back(r);
        }
    }
    if (sel >= (int)rows.size()) sel = rows.empty() ? 0 : (int)rows.size() - 1;
    if (sel < 0) sel = 0;
    keepSelVisible();
    app->markDirty();
}

void HistoryScreen::keepSelVisible() {
    if (sel < firstRow) firstRow = sel;
    if (sel >= firstRow + kRowsPerPage) firstRow = sel - kRowsPerPage + 1;
    if (firstRow < 0) firstRow = 0;
}

// Merges the account's history list with this app's plays. Used on success and on failure/timeout
// (then only the local plays are shown).
void HistoryScreen::finishAccount(bool ok, const std::vector<pt::net::FeedItem>* merged) {
    loading = false;
    wd.stop();
    app->setBusy(false);
    pt::store::StoreData st = nav::loadStore();
    std::map<std::string, pt::store::HistoryEntry> byId;
    for (auto& h : st.history) byId[h.id] = h;
    rows.clear();
    if (ok && merged) {
        for (auto& fi : *merged) {
            if (fi.type != pt::net::FeedItemType::Video) continue;
            Row r;
            r.id = fi.video.id;
            r.title = fi.video.title;
            r.channel = fi.video.channelName;
            r.channelId = fi.video.channelId;
            r.thumbUrl = thumbUrlFor(fi.video.id, fi.video.thumbnail);
            r.dur = fi.video.durationSec;
            r.pos = 0;
            r.fromAccount = true;
            auto it = byId.find(r.id);
            if (it != byId.end()) {
                r.pos = it->second.positionSec;
                if (r.dur == 0) r.dur = it->second.durationSec;
                if (r.channelId.empty()) r.channelId = it->second.channelId;
                r.fromAccount = false;
            }
            rows.push_back(r);
        }
    } else {
        // Account list unavailable: this app's plays, newest first.
        for (auto& h : st.history) {
            Row r;
            r.id = h.id; r.title = h.title; r.channel = h.channel; r.channelId = h.channelId;
            r.thumbUrl = thumbUrlFor(h.id, std::string());
            r.dur = h.durationSec; r.pos = h.positionSec; r.fromAccount = false;
            rows.push_back(r);
        }
    }
    if (sel >= (int)rows.size()) sel = rows.empty() ? 0 : (int)rows.size() - 1;
    keepSelVisible();
    app->markDirty();
}

void HistoryScreen::loadAccount() {
    if (!account::signedIn()) return;
    if (accountReqId) { net::Api::cancel(accountReqId); accountReqId = 0; }
    loading = true;
    app->setBusy(true);
    wd.start();

    pt::store::StoreData d = nav::loadStore();
    std::vector<historymerge::PlayEntry> entries;
    for (auto& h : d.history) {
        historymerge::PlayEntry e;
        e.video.id = h.id; e.video.title = h.title; e.video.channelName = h.channel;
        e.video.durationSec = h.durationSec;
        e.t = h.watchedAt;
        entries.push_back(e);
    }
    auto session = std::make_shared<historymerge::Session>((long long)millis(), entries);

    accountReqId = net::Api::acctBrowse("FEhistory", [this, session](net::Result<pt::net::FeedPage> r) {
        accountReqId = 0;
        if (!r.ok) {
            finishAccount(false, nullptr);
            return;
        }
        bool last = r.value.continuation.empty();
        auto merged = session->page(r.value.items, last);
        finishAccount(true, &merged);
    });
}

void HistoryScreen::onEnter() {
    if (started) return;
    started = true;
    refreshLocal();
    loadAccount();
}

void HistoryScreen::onLeave() {
    if (accountReqId) { net::Api::cancel(accountReqId); accountReqId = 0; }
    wd.stop();
    app->setBusy(false);
}

// Coming back from a video: the local plays may have changed, the account list is kept.
void HistoryScreen::onResume() {
    if (!account::signedIn()) refreshLocal();
    app->markDirty();
}

void HistoryScreen::tick() {
    if (loading && wd.expired()) {
        if (accountReqId) { net::Api::cancel(accountReqId); accountReqId = 0; }
        finishAccount(false, nullptr);
    }
}

// The video menu of the selected row (from 'm' or Sym+Enter).
void HistoryScreen::openMenu() {
    if (sel < 0 || sel >= (int)rows.size()) return;
    const Row& r = rows[sel];
    pt::net::VideoItem v;
    v.id = r.id;
    v.title = r.title;
    v.channelName = r.channel;
    v.channelId = r.channelId;   // "Open channel" in the menu needs it
    v.durationSec = r.dur;
    v.thumbnail = r.thumbUrl;
    nav::videoMenu(v);
}

void HistoryScreen::onEvent(const InputEvent& ev) {
    if (confirmClear) {
        // Clear-all confirmation: Enter/OK = yes, Back/ESC = no. Nothing else gets through.
        if (scr::isOk(ev)) {
            confirmClear = false;
            pt::store::StoreData d;
            pt::store::StoreData old = nav::loadStore();
            d.subscriptions = old.subscriptions;
            d.watchLater = old.watchLater;
            d.searchHistory = old.searchHistory;
            nav::saveStore(d);
            refreshLocal();
            app->toast(i18n::tr(i18n::K_REMOVED));
        } else if (scr::isBack(ev)) {
            confirmClear = false;
        }
        app->markDirty();
        return;
    }
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'd')) {
            if (sel >= 0 && sel < (int)rows.size()) {
                std::string id = rows[sel].id;
                pt::store::StoreData d = nav::loadStore();
                pt::store::StoreData nd;
                // remove
                for (auto& h : d.history) if (h.id != id) nd.history.push_back(h);
                nd.subscriptions = d.subscriptions;
                nd.watchLater = d.watchLater;
                nd.searchHistory = d.searchHistory;
                nav::saveStore(nd);
                if (account::signedIn()) {
                    rows.erase(rows.begin() + sel);
                    if (sel >= (int)rows.size() && !rows.empty()) sel = (int)rows.size() - 1;
                } else {
                    refreshLocal();
                }
            }
            app->markDirty();
            return;
        }
        if (scr::isLetter(ev, 'c')) {
            confirmClear = true;
            app->markDirty();
            return;
        }
        if (scr::isLetter(ev, 'p')) {
            settings::setHistoryPaused(!settings::historyPaused());
            app->toast(settings::historyPaused() ? i18n::tr(i18n::K_HISTORY_PAUSED) : i18n::tr(i18n::K_TOAST_SAVED));
            app->markDirty();
            return;
        }
        if (scr::isLetter(ev, 'r')) {
            refreshLocal();
            loadAccount();
            app->markDirty();
            return;
        }
        if (scr::isLetter(ev, 'm')) {
            openMenu();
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
            if (ev.sym) {
                openMenu();   // Sym+Enter: the video menu, as in the feed lists
            } else if (sel >= 0 && sel < (int)rows.size()) {
                nav::openVideo(rows[sel].id);
            }
            return;
        }
    }
    app->markDirty();
}

// Starts the thumbnail of one row (64x36 box scale). Nothing happens while a request is
// pending or while a failed one is cooling down; the pixels are pinned once they arrive.
void HistoryScreen::requestThumb(Row& r) {
    if (r.thumbUrl.empty()) return;
    if (!r.thumb) r.thumb = std::make_shared<ThumbSlot>();
    ThumbSlot& t = *r.thumb;
    if (t.px) return;
    if (t.requested && net::thumbs::isPending(t.req)) return;
    if (millis() < t.retryAt) return;
    t.requested = true;
    std::weak_ptr<ThumbSlot> wp = r.thumb;
    t.req = net::thumbs::request(r.thumbUrl, kThumbW, kThumbH,
        [wp](uint32_t id, uint16_t* px, int w, int h) {
            // Runs from App::post(), possibly after the row was removed: then the slot is gone.
            std::shared_ptr<ThumbSlot> s = wp.lock();
            if (!s || (s->req != 0 && s->req != id)) return;
            s->req = 0;
            s->requested = false;
            if (px) {
                s->failures = 0;
                s->retryAt = 0;
                if (px != s->px) {
                    if (s->px) net::thumbs::unpin(s->px);
                    net::thumbs::pin(px);
                    s->px = px;
                }
                s->w = w;
                s->h = h;
            } else {
                if (s->failures < 255) s->failures++;
                s->retryAt = millis() + thumbBackoffMs(s->failures);
            }
            if (g_app) g_app->markDirty();
        });
}

// One row: focus box, thumbnail, progress under it, title and channel (one line each).
void HistoryScreen::drawRow(lgfx::LGFX_Sprite& c, Row& r, bool focused, int y) {
    if (focused) {
        // Same focus as the feed lists: a dark row with a 2 px red bar on the left.
        c.fillRect(2, y + 1, 316, kRowH - 2, theme::FOCUS);
        c.fillRect(2, y + 1, 2, kRowH - 2, theme::ACCENT);
    }
    const int tx = 8, ty = y + 3;
    requestThumb(r);
    const ThumbSlot* t = r.thumb.get();
    if (t && t->px) {
        c.pushImage(tx, ty, t->w, t->h, (const lgfx::rgb565_t*)t->px);
    } else {
        c.fillRect(tx, ty, kThumbW, kThumbH, theme::DIVIDER);
    }
    // Progress bar under the thumbnail, only when the length is known.
    if (r.dur > 0) {
        float frac = (float)r.pos / (float)r.dur;
        if (frac < 0) frac = 0;
        if (frac > 1) frac = 1;
        ui::ProgressBar::draw(c, tx, ty + kThumbH + 1, kThumbW, 3, frac);
    }
    // Title (16 px) and channel (12 px), one line each, ellipsised.
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_16, r.title, kTextW), kTextX, y + 4,
                    theme::TEXT, &fonts::lgfxJapanGothicP_16);
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, r.channel, kTextW), kTextX, y + 24,
                    theme::META, &fonts::lgfxJapanGothicP_12);
}

void HistoryScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::drawText(c, i18n::tr(i18n::K_HISTORY), 8, 20, theme::TEXT, &fonts::lgfxJapanGothicP_16);
    if (settings::historyPaused()) {
        theme::drawText(c, i18n::tr(i18n::K_HISTORY_PAUSED), 56, 24, theme::META, &fonts::lgfxJapanGothicP_12);
    }
    if (rows.empty()) {
        if (loading) scr::drawLoading(c, 8, kFirstY + 4);
        else theme::drawText(c, i18n::tr(i18n::K_EMPTY_HISTORY), 8, kFirstY + 4, theme::META,
                             &fonts::lgfxJapanGothicP_12);
    } else {
        for (int k = 0; k < kRowsPerPage && firstRow + k < (int)rows.size(); ++k) {
            const int i = firstRow + k;
            drawRow(c, rows[i], i == sel, kFirstY + k * kRowH);
        }
    }
    if (confirmClear) {
        // The question sits just above the footer; the footer names the keys.
        c.fillRect(0, 196, 320, ui::kFooterRuleY - 196, theme::MODAL);
        theme::drawText(c, i18n::tr(i18n::K_CONFIRM_CLEAR_HISTORY), 8, 200, theme::TEXT, &fonts::lgfxJapanGothicP_12);
    }
    if (confirmClear) {
        ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_YES)}, {"Back", i18n::tr(i18n::K_LBL_NO)}});
    } else {
        ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_PLAY)},
                               {"D", i18n::tr(i18n::K_LBL_DELETE)}, {"C", i18n::tr(i18n::K_LBL_CLEAR_ALL)},
                               {"Back", i18n::tr(i18n::K_LBL_BACK)}});
    }
}
