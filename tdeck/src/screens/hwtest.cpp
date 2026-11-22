#include "screens/hwtest.h"
#include "core/i18n.h"
#include "core/app.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "hal/power.h"
#include "hal/sdcard.h"
#include "hal/audio_out.h"
#include "hal/input.h"
#include "core/wifi_mgr.h"
#include "core/log.h"
#include <Arduino.h>
#include <esp_heap_caps.h>

void HwTestScreen::onEnter() { lastEvent = "-"; }
void HwTestScreen::onLeave() {}
void HwTestScreen::tick() {}

void HwTestScreen::onEvent(const InputEvent& ev) {
  // Back (Backspace or ESC) leaves the test.
  if (scr::isBack(ev)) { app->pop(); return; }
  // 'm' mounts the SD card: an explicit action, not a side effect of drawing.
  if (scr::isLetter(ev, 'm')) {
    const bool ok = sdcard::mounted() || sdcard::mount();
    app->toast(i18n::tr(ok ? i18n::K_SD_MOUNT_OK : i18n::K_SD_MOUNT_FAIL));
    app->markDirty();
    return;
  }
  char buf[64];
  if (ev.type == InputEvent::Key) snprintf(buf, sizeof(buf), "%s code=%u pressed=%d", i18n::tr(i18n::K_EV_KEY), ev.key, ev.pressed);
  else if (ev.type == InputEvent::Char) snprintf(buf, sizeof(buf), "%s '%c' (0x%02x)", i18n::tr(i18n::K_EV_CHAR), ev.ch, (unsigned char)ev.ch);
  else if (ev.type == InputEvent::Tap) snprintf(buf, sizeof(buf), "%s x=%d y=%d", i18n::tr(i18n::K_EV_TAP), ev.x, ev.y);
  else if (ev.type == InputEvent::Swipe) snprintf(buf, sizeof(buf), "%s dy=%d", i18n::tr(i18n::K_EV_SWIPE), ev.dy);
  else snprintf(buf, sizeof(buf), "type=%d", (int)ev.type);
  lastEvent = buf;
  // beep on click
  if (ev.type == InputEvent::Key && (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER)) {
    if (millis() - lastBeep > 300) {
      lastBeep = millis();
      if (!audio_out::isRunning()) audio_out::begin(22050);
      audio_out::beep(880, 100);
    }
  }
  app->markDirty();
}

void HwTestScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
  c.fillScreen(theme::BG);
  theme::titleFont(c); c.setTextColor(theme::TEXT);
  c.setCursor(8, 18); c.print(i18n::tr(i18n::K_HWTEST));
  theme::bodyFont(c);
  char buf[96];
  const lgfx::IFont* f = &fonts::lgfxJapanGothicP_12;
  int y = 40;
  theme::drawText(c, std::string(i18n::tr(i18n::K_LAST_EVENT)) + ": " + lastEvent, 8, y, theme::TEXT, f); y += 16;
  snprintf(buf, sizeof(buf), "%s: %u%% (%dmV)", i18n::tr(i18n::K_HWTEST_BATTERY), power::batteryPercent(), power::batteryMv());
  theme::drawText(c, buf, 8, y, theme::TEXT, f); y += 16;
  snprintf(buf, sizeof(buf), "%s: %lu  %s: %lu", i18n::tr(i18n::K_FREE_HEAP), (unsigned long)ESP.getFreeHeap(),
           i18n::tr(i18n::K_FREE_PSRAM), (unsigned long)ESP.getFreePsram());
  theme::drawText(c, buf, 8, y, theme::TEXT, f); y += 16;
  theme::drawText(c, std::string(i18n::tr(i18n::K_HWTEST_SD)) + ": " +
                     i18n::tr(sdcard::mounted() ? i18n::K_OK : i18n::K_NG), 8, y, theme::TEXT, f);
  y += 16;
  theme::drawText(c, std::string(i18n::tr(i18n::K_STATUS_WIFI)) + ": " +
                     i18n::tr(wifi_mgr::connected() ? i18n::K_CONNECTED_STATE : i18n::K_OFFLINE), 8, y, theme::TEXT, f);
  ui::drawFooterHint(c, {{"", i18n::tr(i18n::K_LBL_TRACKBALL_KEYS)}, {"M", i18n::tr(i18n::K_LBL_MOUNT_SD)},
                         {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
