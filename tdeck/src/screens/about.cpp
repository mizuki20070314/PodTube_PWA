#include "screens/about.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/settings.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "screens/common.h"
#include <Arduino.h>

void AboutScreen::onEnter() {}
void AboutScreen::onLeave() {}
void AboutScreen::tick() {}
void AboutScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    app->markDirty();
}
void AboutScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::titleFont(c); c.setTextColor(theme::TEXT);
    c.setCursor(8, 20); c.print(i18n::tr(i18n::K_ABOUT));
    theme::bodyFont(c);
    int y = 40;
    c.setCursor(8, y); c.print("PodTube for T-Deck Plus"); y += 14;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s 0.1", i18n::tr(i18n::K_VERSION)); c.setCursor(8, y); c.print(buf); y += 14;
    snprintf(buf, sizeof(buf), "%s: %lu", i18n::tr(i18n::K_FREE_HEAP), (unsigned long)ESP.getFreeHeap()); c.setCursor(8,y); c.print(buf); y+=14;
    snprintf(buf, sizeof(buf), "%s: %lu", i18n::tr(i18n::K_FREE_PSRAM), (unsigned long)ESP.getFreePsram()); c.setCursor(8,y); c.print(buf); y+=14;
    c.setCursor(8,y); c.print("LovyanGFX (FreeBSD)"); y+=12;
    c.setCursor(8,y); c.print("ArduinoJson (MIT)"); y+=12;
    c.setCursor(8,y); c.print("JPEGDEC (Apache-2.0)"); y+=12;
    c.setCursor(8,y); c.print("PodTube (MIT)"); y+=12;
    ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
