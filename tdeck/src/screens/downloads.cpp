#include "screens/downloads.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "player/download.h"
#include "player/player.h"
#include "hal/sdcard.h"
#include <Arduino.h>

namespace {
constexpr int kRowH = 26;
constexpr int kFirstY = 70;
constexpr int kRowsPerPage = (ui::kFooterRuleY - kFirstY) / kRowH;  // 5 rows above the footer rule
}

void DownloadsScreen::reload() {
    items = player::download::list();
    if (sel >= (int)items.size() && !items.empty()) sel = (int)items.size() - 1;
    if (sel < 0) sel = 0;
    keepSelVisible();
    app->markDirty();
}

void DownloadsScreen::keepSelVisible() {
    if (sel < firstRow) firstRow = sel;
    if (sel >= firstRow + kRowsPerPage) firstRow = sel - kRowsPerPage + 1;
    if (firstRow < 0) firstRow = 0;
}

void DownloadsScreen::onEnter() {
    reload();
}

void DownloadsScreen::onLeave() {
    if (playing) {
        player::Player::instance().setVideoVisible(false);
        player::Player::instance().stop();
        playing = false;
    }
    app->setNowPlaying("");
}

// The picture belongs to the player only while this screen plays a file and is not covered.
void DownloadsScreen::applyVideoLayer() {
    const bool show = playing && !covered;
    player::Player::instance().setVideoVisible(show);
}

void DownloadsScreen::onPause() {
    covered = true;
    applyVideoLayer();
}

void DownloadsScreen::onResume() {
    covered = false;
    reload();
    applyVideoLayer();
}

void DownloadsScreen::tick() {
    if (player::download::isDownloading()) app->markDirty();
}

void DownloadsScreen::onEvent(const InputEvent& ev) {
    if (playing) {
        if (scr::isBack(ev)) {
            // Back leaves the player and shows the list again.
            player::Player::instance().stop();
            playing = false;
            app->setNowPlaying("");
            applyVideoLayer();
            app->markDirty();
            return;
        }
        if (ev.type == InputEvent::Key) {
            if (scr::isOk(ev) || ev.key == InputEvent::K_SPACE) { player::Player::instance().toggle(); app->markDirty(); return; }
            if (ev.key == InputEvent::K_LEFT) { player::Player::instance().seekBy(-10); app->markDirty(); return; }
            if (ev.key == InputEvent::K_RIGHT) { player::Player::instance().seekBy(10); app->markDirty(); return; }
        }
        return;
    }
    if (failed) {
        // The error view: 'r' tries the same file again, Back returns to the list.
        if (scr::isBack(ev)) { failed = false; app->markDirty(); return; }
        if (scr::isLetter(ev, 'r')) { startItem(sel); app->markDirty(); return; }
        return;
    }
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'd')) {
            if (sel >= 0 && sel < (int)items.size()) {
                player::download::removeItem(items[sel].videoId);
                reload();
            }
            return;
        }
        if (scr::isLetter(ev, 'r')) { reload(); return; }
        nav::handleGlobal(ev);
        return;
    }
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_DOWN) { if (sel + 1 < (int)items.size()) ++sel; keepSelVisible(); app->markDirty(); return; }
        if (ev.key == InputEvent::K_UP) { if (sel > 0) --sel; keepSelVisible(); app->markDirty(); return; }
        if (scr::isOk(ev)) {
            startItem(sel);
            app->markDirty();
            return;
        }
    }
    app->markDirty();
}

// Starts one downloaded file. When the player does not start it (Player::open() returns
// false), the error view says so instead of leaving an empty screen.
void DownloadsScreen::startItem(int index) {
    if (index < 0 || index >= (int)items.size()) return;
    const player::download::Item& it = items[index];
    if (!player::Player::instance().open(it.path, pt::net::PlayInfo{}, 0, player::PlayerMode::Video)) {
        playing = false;
        failed = true;
        failMsg = scr::playFailedText();
        return;
    }
    failed = false;
    playing = true;
    covered = false;
    app->setNowPlaying(it.title);
    applyVideoLayer();
}

void DownloadsScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    if (playing) return;  // the player owns the picture
    c.fillScreen(theme::BG);
    if (failed) {
        scr::drawErrorView(c, 0, 40, 320, failMsg, false);   // shows R 再試行
        ui::drawFooterHint(c, {{"R", i18n::tr(i18n::K_LBL_RETRY)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
        return;
    }
    theme::titleFont(c); c.setTextColor(theme::TEXT);
    c.setCursor(8, 20); c.print(i18n::tr(i18n::K_DOWNLOADS_TITLE));
    theme::bodyFont(c);
    // SD free
    char buf[64];
    if (sdcard::mounted()) snprintf(buf, sizeof(buf), "%s: %llu", i18n::tr(i18n::K_SD_FREE), (unsigned long long)sdcard::freeBytes());
    else snprintf(buf, sizeof(buf), "%s", i18n::tr(i18n::K_SD_NOT_MOUNTED));
    c.setTextColor(theme::META); c.setCursor(8, 36); c.print(buf);
    if (player::download::isDownloading()) {
        c.setTextColor(theme::ACCENT); c.setCursor(8, 52); c.print(i18n::tr(i18n::K_BUSY));
    }
    if (items.empty()) {
        c.setTextColor(theme::META); c.setCursor(8, 66); c.print(i18n::tr(i18n::K_EMPTY_DOWNLOADS));
    } else {
        int y = kFirstY;
        for (int k = 0; k < kRowsPerPage && firstRow + k < (int)items.size(); ++k) {
            int i = firstRow + k;
            const bool focused = (i == sel);
            if (focused) c.fillRoundRect(4, y - 2, 312, kRowH, 4, theme::FOCUS);
            theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, items[i].title, 300),
                            8, y, focused ? theme::ACCENT : theme::TEXT, &fonts::lgfxJapanGothicP_12);
            theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, items[i].author, 300),
                            8, y + 12, theme::META, &fonts::lgfxJapanGothicP_12);
            y += kRowH;
        }
    }
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_PLAY)},
                           {"D", i18n::tr(i18n::K_LBL_DELETE)}, {"R", i18n::tr(i18n::K_LBL_REFRESH)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
