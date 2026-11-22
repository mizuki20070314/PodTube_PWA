#include "screens/settings.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/settings.h"
#include "core/account.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "ui/format.h"
#include "hal/input.h"
#include "hal/display.h"
#include "hal/power.h"
#include "hal/audio_out.h"
#include "screens/wifi_setup.h"
#include "player/player.h"
#include "screens/server_setup.h"
#include "screens/hwtest.h"
#include "screens/diag.h"
#include "screens/about.h"
#include "screens/touch_calib.h"
#include <algorithm>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

namespace {
constexpr int kListTop = 40;   // the title ends at y 36
}

SettingsScreen::SettingsScreen() {
    // Enter opens a row with a chevron; on a value row it cycles the value (as before).
    menu_.onSelect = [this](int idx) {
        if (idx < 0 || idx >= static_cast<int>(menu_.rows.size())) return;
        const int id = menu_.rows[idx].id;
        if (menu_.rows[idx].chevron) open(id);
        else change(id, 1);
    };
    menu_.onChange = [this](int idx, int delta) {
        if (idx < 0 || idx >= static_cast<int>(menu_.rows.size())) return;
        change(menu_.rows[idx].id, delta);
    };
}

void SettingsScreen::rebuild() {
    std::vector<ui::MenuRow> rows;
    auto header = [&rows](i18n::Key label) {
        ui::MenuRow r;
        r.label = i18n::tr(label);
        r.header = true;
        rows.push_back(r);
    };
    auto item = [&rows](int id, i18n::Key label, const std::string& value, bool changeable, bool chevron) {
        ui::MenuRow r;
        r.label = i18n::tr(label);
        r.value = value;
        r.id = id;
        r.changeable = changeable;
        r.chevron = chevron;
        rows.push_back(r);
    };

    // Auto-sleep: "Off" for 0, otherwise minutes.
    std::string sleep;
    const int mins = settings::autoSleepMin();
    if (mins <= 0) {
        sleep = i18n::tr(i18n::K_OFF);
    } else {
        char buf[24];
        snprintf(buf, sizeof(buf), i18n::tr(i18n::K_MIN_N), mins);
        sleep = buf;
    }

    const int q = settings::videoQ();
    const char* quality = (q == 12) ? i18n::tr(i18n::K_LOW)
                        : (q == 8)  ? i18n::tr(i18n::K_MID)
                                    : i18n::tr(i18n::K_HIGH);
    char size[24];
    snprintf(size, sizeof(size), "%dx%d", settings::videoW(), settings::videoH());

    header(i18n::K_SECT_DISPLAY);
    item(I_LANG, i18n::K_LANGUAGE,
         settings::hl() == "en" ? i18n::tr(i18n::K_LANG_NAME_EN) : i18n::tr(i18n::K_LANG_NAME_JA),
         true, false);
    item(I_BRIGHT, i18n::K_BRIGHTNESS, ui::fmt::percent(settings::brightness(), 255), true, false);
    item(I_KBDBL, i18n::K_KEYBOARD_BACKLIGHT, ui::fmt::percent(settings::kbdBacklight(), 255), true, false);
    item(I_AUTOSLEEP, i18n::K_AUTO_SLEEP, sleep, true, false);

    header(i18n::K_SECT_PLAYBACK);
    item(I_MODE, i18n::K_DEFAULT_MODE,
         i18n::tr(settings::autoplay() ? i18n::K_VIDEO_MODE : i18n::K_AUDIO_ONLY), true, false);
    item(I_VOLUME, i18n::K_VOLUME, ui::fmt::percent(settings::volume(), 100), true, false);
    item(I_VIDEOSIZE, i18n::K_VIDEO_SIZE, size, true, false);
    item(I_FPS, i18n::K_FPS, ui::fmt::fps(settings::videoFps()), true, false);
    item(I_QUALITY, i18n::K_JPEG_QUALITY, quality, true, false);
    item(I_AUDIORATE, i18n::K_AUDIO_RATE, ui::fmt::khz(settings::audioRate()), true, false);

    header(i18n::K_SECT_NETWORK);
    item(I_REGION, i18n::K_REGION, settings::gl(), true, false);
    item(I_WIFI, i18n::K_WIFI, "", false, true);
    item(I_SERVER, i18n::K_SERVER, "", false, true);

    header(i18n::K_SECT_SYSTEM);
    item(I_HISTPAUSE, i18n::K_PAUSE_HISTORY,
         i18n::tr(settings::historyPaused() ? i18n::K_ON : i18n::K_OFF), true, false);
    item(I_TOUCH, i18n::K_TOUCH_CALIBRATION, "", false, true);
    item(I_HWTEST, i18n::K_HARDWARE_TEST, "", false, true);
    item(I_DIAG, i18n::K_DIAGNOSTICS, "", false, true);
    item(I_ABOUT, i18n::K_ABOUT, "", false, true);

    menu_.setRows(std::move(rows));
}

void SettingsScreen::change(int id, int delta) {
    switch (id) {
        case I_LANG: {
            std::string hl = settings::hl();
            hl = (hl == "ja") ? "en" : "ja";
            settings::setHl(hl);
            i18n::setLang(hl == "en" ? i18n::LANG_EN : i18n::LANG_JA);
            break;
        }
        case I_REGION: {
            std::string gl = settings::gl();
            // toggle common
            gl = (gl == "JP") ? "US" : "JP";
            settings::setGl(gl);
            break;
        }
        case I_VIDEOSIZE: {
            int w = settings::videoW();
            if (w == 320) { settings::setVideoW(240); settings::setVideoH(135); }
            else if (w == 240) { settings::setVideoW(160); settings::setVideoH(90); }
            else { settings::setVideoW(320); settings::setVideoH(180); }
            break;
        }
        case I_FPS: {
            // 10 12 15 20 24 30. A stored value that is not in the list (an old 5 or 8) starts
            // from the nearest listed rate.
            const int opts[] = {10, 12, 15, 20, 24, 30};
            const int n = (int)(sizeof(opts) / sizeof(opts[0]));
            const int f = settings::videoFps();
            int idx = 0;
            for (int i = 1; i < n; i++) {
                const int dNew = opts[i] > f ? opts[i] - f : f - opts[i];
                const int dCur = opts[idx] > f ? opts[idx] - f : f - opts[idx];
                if (dNew < dCur) idx = i;
            }
            idx = (idx + (delta > 0 ? 1 : n - 1)) % n;
            settings::setVideoFps(opts[idx]);
            break;
        }
        case I_QUALITY: {
            int q = settings::videoQ();
            if (q == 5) q = 12; // low? Actually 12 low, 8 mid, 5 high. cycle
            else if (q == 12) q = 8;
            else q = 5;
            settings::setVideoQ(q);
            break;
        }
        case I_AUDIORATE: {
            int r = settings::audioRate();
            int opts[] = {16000,22050,32000,44100};
            int idx = 1;
            for (int i=0;i<4;i++) if (opts[i]==r) idx=i;
            idx = (idx + (delta>0?1:3)) % 4;
            settings::setAudioRate(opts[idx]);
            break;
        }
        case I_MODE: {
            settings::setAutoplay(!settings::autoplay());
            break;
        }
        case I_VOLUME: {
            // 1 % per Left/Right. The NVS write waits until the value settles (tick / onLeave).
            int v = settings::volume() + (delta > 0 ? 1 : -1);
            v = std::clamp(v, 0, 100);
            settings::setVolume((uint8_t)v);
            player::Player::instance().setVolume((uint8_t)v);   // output gain + HUD
            break;
        }
        case I_BRIGHT: {
            int v = settings::brightness() + delta*16;
            v = std::clamp(v, 10, 255);
            settings::setBrightness((uint8_t)v);
            // Apply through the panel's Light_PWM (the only LEDC owner).
            display::setBrightness((uint8_t)v);
            break;
        }
        case I_KBDBL: {
            int v = settings::kbdBacklight() + delta*16;
            v = std::clamp(v, 0, 255);
            settings::setKbdBacklight((uint8_t)v);
            input::setKeyboardBacklight(settings::kbdBacklight());
            break;
        }
        case I_AUTOSLEEP: {
            int v = settings::autoSleepMin() + delta;
            v = std::clamp(v, 0, 60);
            settings::setAutoSleepMin(v);
            break;
        }
        case I_HISTPAUSE: {
            settings::setHistoryPaused(!settings::historyPaused());
            break;
        }
        default: break;
    }
    rebuild();
    app->markDirty();
}

void SettingsScreen::open(int id) {
    if (id == I_WIFI) app->push(std::make_unique<WifiSetupScreen>());
    else if (id == I_SERVER) app->push(std::make_unique<ServerSetupScreen>());
    else if (id == I_TOUCH) app->push(std::make_unique<TouchCalibScreen>());
    else if (id == I_HWTEST) app->push(std::make_unique<HwTestScreen>());
    else if (id == I_DIAG) app->push(std::make_unique<DiagScreen>());
    else if (id == I_ABOUT) app->push(std::make_unique<AboutScreen>());
    app->markDirty();
}

void SettingsScreen::onEnter() {
    rebuild();
}

void SettingsScreen::onLeave() {
    // apply brightness? no
    settings::flushVolume();   // the volume goes to NVS now if it has not settled yet
}

void SettingsScreen::onResume() {
    rebuild();
    app->markDirty();
}

void SettingsScreen::tick() {
    settings::saveVolumeIfSettled(millis());
    if (menu_.animate()) app->markDirty();
}

void SettingsScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (ev.ch == 'r' || ev.ch == 'R') { rebuild(); app->markDirty(); return; }
        nav::handleGlobal(ev);
        return;
    }
    menu_.handleEvent(ev);   // Up/Down move, Left/Right change, Enter opens or cycles
    app->markDirty();
}

void SettingsScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::drawText(c, i18n::tr(i18n::K_SETTINGS), 8, 20, theme::TEXT, &fonts::lgfxJapanGothicP_16);
    menu_.draw(c, 0, kListTop, 320, ui::kFooterRuleY - kListTop);
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)},
                           {"←→", i18n::tr(i18n::K_LBL_CHANGE)},
                           {"Enter", i18n::tr(i18n::K_LBL_OK)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
