#include "screens/subscriptions.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/account.h"
#include "core/store_codec.h"
#include "core/subimport.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "hal/sdcard.h"
#include "net/api.h"
#include <SD.h>
#include <cstdio>
#include <memory>
#include <algorithm>
#include <set>

namespace {
constexpr int kRowH = 14;
constexpr int kFirstY = 40;
constexpr int kRowsPerPage = (ui::kFooterRuleY - kFirstY) / kRowH;  // 13 rows, the last one ends at y 221
}

void SubscriptionsScreen::rebuild() {
    rows.clear();
    pt::store::StoreData d = nav::loadStore();
    for (auto& s : d.subscriptions) {
        Row r; r.id = s.channelId; r.name = s.name; rows.push_back(r);
    }
    if (sel >= (int)rows.size()) sel = rows.empty() ? 0 : (int)rows.size() - 1;
    if (sel < 0) sel = 0;
    keepSelVisible();
    app->markDirty();
}

void SubscriptionsScreen::keepSelVisible() {
    if (sel < firstRow) firstRow = sel;
    if (sel >= firstRow + kRowsPerPage) firstRow = sel - kRowsPerPage + 1;
    if (firstRow < 0) firstRow = 0;
}

void SubscriptionsScreen::importFromSd() {
    if (!sdcard::mounted()) sdcard::mount();
    if (!sdcard::mounted()) { app->toast(i18n::tr(i18n::K_SD_NOT_MOUNTED)); return; }
    // list files in /podtube
    if (!SD.exists("/podtube")) { app->toast(i18n::tr(i18n::K_NO_PODTUBE_DIR)); return; }
    File dir = SD.open("/podtube");
    int added = 0;
    pt::store::StoreData d = nav::loadStore();
    std::set<std::string> known;
    for (auto& s : d.subscriptions) known.insert(s.channelId);
    while (true) {
        File f = dir.openNextFile();
        if (!f) break;
        if (!f.isDirectory()) {
            size_t sz = f.size();
            std::vector<char> buf(sz+1, 0);
            f.read((uint8_t*)buf.data(), sz);
            f.close();
            std::string text(buf.data(), sz);
            auto parsed = subimport::parse(text);
            for (auto& ch : parsed) {
                if (known.count(ch.channelId)) continue;
                known.insert(ch.channelId);
                pt::store::Subscription s; s.channelId = ch.channelId; s.name = ch.name; s.avatar = "";
                d.subscriptions.push_back(s);
                added++;
            }
        } else f.close();
    }
    dir.close();
    nav::saveStore(d);
    char msg[64];
    snprintf(msg, sizeof msg, i18n::tr(i18n::K_IMPORTED_N), added);
    app->toast(msg);
    rebuild();
}

void SubscriptionsScreen::stopFetch() {
    if (channelsReqId) { net::Api::cancel(channelsReqId); channelsReqId = 0; }
    if (subsReqId) { net::Api::cancel(subsReqId); subsReqId = 0; }
    wd.stop();
    app->setBusy(false);
}

// Adds the account's channels that are not stored yet, then shows the list.
void SubscriptionsScreen::mergeAccount(const std::vector<pt::net::ChannelItem>& list) {
    pt::store::StoreData d = nav::loadStore();
    std::set<std::string> known;
    for (auto& s : d.subscriptions) known.insert(s.channelId);
    for (auto& c : list) {
        if (c.id.empty() || known.count(c.id)) continue;
        pt::store::Subscription s; s.channelId = c.id; s.name = c.name; s.avatar = c.avatar;
        d.subscriptions.push_back(s);
        known.insert(c.id);
    }
    nav::saveStore(d);
    rebuild();
}

void SubscriptionsScreen::fetchAccount() {
    if (!account::signedIn()) return;
    stopFetch();
    wd.start();
    app->setBusy(true);
    // Both lists are merged; the spinner stops when both answered (or the watchdog expires).
    channelsReqId = net::Api::acctChannels([this](net::Result<std::vector<pt::net::ChannelItem>> r) {
        channelsReqId = 0;
        if (r.ok) mergeAccount(r.value);
        if (!channelsReqId && !subsReqId) { wd.stop(); app->setBusy(false); }
        app->markDirty();
    });
    subsReqId = net::Api::acctSubscriptions([this](net::Result<std::vector<pt::net::ChannelItem>> r) {
        subsReqId = 0;
        if (r.ok) mergeAccount(r.value);
        if (!channelsReqId && !subsReqId) { wd.stop(); app->setBusy(false); }
        app->markDirty();
    });
}

void SubscriptionsScreen::onEnter() {
    if (started) return;
    started = true;
    rebuild();
    fetchAccount();
}

void SubscriptionsScreen::onLeave() {
    stopFetch();
}

// Coming back: keep the list and the selection; the local store may have changed.
void SubscriptionsScreen::onResume() {
    rebuild();
    app->markDirty();
}

void SubscriptionsScreen::tick() {
    if ((channelsReqId || subsReqId) && wd.expired()) {
        // Show what is stored locally; the account lists are not required.
        stopFetch();
        app->markDirty();
    }
}

void SubscriptionsScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'i')) { importFromSd(); app->markDirty(); return; }
        if (scr::isLetter(ev, 'r')) { rebuild(); fetchAccount(); app->markDirty(); return; }
        nav::handleGlobal(ev);
        return;
    }
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_DOWN) { if (sel + 1 < (int)rows.size()) ++sel; keepSelVisible(); app->markDirty(); return; }
        if (ev.key == InputEvent::K_UP) { if (sel > 0) --sel; keepSelVisible(); app->markDirty(); return; }
        if (scr::isOk(ev)) {
            if (sel >= 0 && sel < (int)rows.size()) nav::openChannel(rows[sel].id);
            return;
        }
    }
    app->markDirty();
}

void SubscriptionsScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::titleFont(c); c.setTextColor(theme::TEXT);
    c.setCursor(8, 20); c.print(i18n::tr(i18n::K_SUBSCRIBED_CHANNELS));
    theme::bodyFont(c);
    if (rows.empty()) {
        if (channelsReqId || subsReqId) scr::drawLoading(c, 8, 40);
        else theme::drawText(c, i18n::tr(i18n::K_EMPTY_SUBS), 8, 40, theme::META, &fonts::lgfxJapanGothicP_12);
    } else {
        int y = kFirstY;
        for (int k = 0; k < kRowsPerPage && firstRow + k < (int)rows.size(); ++k) {
            int i = firstRow + k;
            const bool focused = (i == sel);
            if (focused) c.fillRoundRect(4, y - 1, 312, kRowH, 3, theme::FOCUS);
            theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12,
                                              rows[i].name.empty() ? rows[i].id : rows[i].name, 300),
                            8, y, focused ? theme::ACCENT : theme::TEXT, &fonts::lgfxJapanGothicP_12);
            y += kRowH;
        }
    }
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_OPEN)},
                           {"I", i18n::tr(i18n::K_LBL_IMPORT_SD)}, {"R", i18n::tr(i18n::K_LBL_REFRESH)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
