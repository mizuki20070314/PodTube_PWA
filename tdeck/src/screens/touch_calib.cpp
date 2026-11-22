#include "screens/touch_calib.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/settings.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "hal/input.h"
#include "screens/common.h"

void TouchCalibScreen::onEnter() {
    input::setTouchTransform(settings::touchSwapXY(), settings::touchInvertX(), settings::touchInvertY());
}

void TouchCalibScreen::onLeave() {}

void TouchCalibScreen::tick() {}

void TouchCalibScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_DOWN) { if (sel < 2) ++sel; app->markDirty(); return; }
        if (ev.key == InputEvent::K_UP) { if (sel > 0) --sel; app->markDirty(); return; }
        if (scr::isOk(ev) || ev.key == InputEvent::K_SPACE) {
            if (sel == 0) settings::setTouchSwapXY(!settings::touchSwapXY());
            else if (sel == 1) settings::setTouchInvertX(!settings::touchInvertX());
            else settings::setTouchInvertY(!settings::touchInvertY());
            input::setTouchTransform(settings::touchSwapXY(), settings::touchInvertX(), settings::touchInvertY());
            app->markDirty(); return;
        }
    }
    app->markDirty();
}

void TouchCalibScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::titleFont(c); c.setTextColor(theme::TEXT);
    c.setCursor(8, 20); c.print(i18n::tr(i18n::K_TOUCH_CALIBRATION));
    theme::bodyFont(c);
    const char* labels[3] = { i18n::tr(i18n::K_TOUCH_SWAP), i18n::tr(i18n::K_TOUCH_INVX), i18n::tr(i18n::K_TOUCH_INVY) };
    bool vals[3] = { settings::touchSwapXY(), settings::touchInvertX(), settings::touchInvertY() };
    int y = 40;
    for (int i = 0; i < 3; ++i) {
        if (i == sel) c.setTextColor(theme::ACCENT); else c.setTextColor(theme::TEXT);
        c.setCursor(8, y); c.print(labels[i]);
        c.setTextColor(theme::META);
        c.setCursor(180, y);
        c.print(i18n::tr(vals[i] ? i18n::K_ON : i18n::K_OFF));
        y += 16;
    }
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_TOGGLE)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
