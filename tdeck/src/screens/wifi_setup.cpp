#include "screens/wifi_setup.h"
#include "core/wifi_mgr.h"
#include "core/settings.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "ui/widgets.h"
#include "hal/input.h"
#include "core/log.h"
#include "screens/server_setup.h"
#include <memory>
#include <vector>
#include <string>

void WifiSetupScreen::onEnter() {
  state = SCANNING;
  ssids.clear();
  sel = 0;
  status.clear();
  scanning = true;
  scanStart = millis();
  wd.start();
}

void WifiSetupScreen::onLeave() {
  wd.stop();
  app->setBusy(false);
}

void WifiSetupScreen::tick() {
  if (state == SCANNING && scanning) {
    if (millis() - scanStart > 100) {
      // Blocking scan (a few seconds at most).
      ssids = wifi_mgr::scan();
      scanning = false;
      wd.stop();
      state = LIST;
      sel = 0;
      app->markDirty();
    } else if (wd.expired()) {
      scanning = false;
      wd.stop();
      state = LIST;
      status = i18n::tr(i18n::K_TIMEOUT);
      app->markDirty();
    }
    return;
  }
  if (state == CONNECTING && connectTicks > 0) {
    // One frame has been drawn with "connecting"; now do the blocking connect.
    if (--connectTicks == 0) doConnect();
  }
}

void WifiSetupScreen::doConnect() {
  app->setBusy(true);
  bool ok = wifi_mgr::connectTo(ssids.empty() ? std::string() : ssids[sel], password, true);
  app->setBusy(false);
  if (ok) {
    app->toast(i18n::tr(i18n::K_CONNECTED));
    // First boot without a server key: continue with the server setup.
    if (app->stackSize() == 1 && !settings::hasAccessKey()) {
      app->replace(std::make_unique<ServerSetupScreen>());
    } else {
      app->pop();
    }
    return;
  }
  status = i18n::tr(i18n::K_CONNECTION_FAIL);
  state = PASSWORD;
  app->markDirty();
}

void WifiSetupScreen::onEvent(const InputEvent& ev) {
  if (state == SCANNING) {
    // The scan is short; Back still leaves at once (the list has no input while scanning).
    if (scr::isBack(ev)) app->pop();
    return;
  }
  if (state == LIST) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
      if (scr::isLetter(ev, 'r')) {
        state = SCANNING; scanning = true; scanStart = millis();
        wd.start();
        app->markDirty();
      }
      return;
    }
    if (ev.type == InputEvent::Key) {
      if (ev.key == InputEvent::K_DOWN) { if (sel + 1 < (int)ssids.size()) ++sel; app->markDirty(); }
      else if (ev.key == InputEvent::K_UP) { if (sel > 0) --sel; app->markDirty(); }
      else if (scr::isOk(ev)) {
        if (ssids.empty()) return;
        password.clear();
        status.clear();
        state = PASSWORD;
        app->markDirty();
      }
    }
    return;
  }
  if (state == PASSWORD) {
    if (ev.type == InputEvent::Char) {
      password.push_back(ev.ch);
      app->markDirty();
      return;
    }
    if (ev.type == InputEvent::Key) {
      if (ev.key == InputEvent::K_BACKSPACE) {
        if (!password.empty()) password.pop_back();
        else state = LIST;   // empty: back to the list
        app->markDirty();
      } else if (ev.key == InputEvent::K_ESC) {
        state = LIST;
        app->markDirty();
      } else if (scr::isOk(ev)) {
        state = CONNECTING;
        connectTicks = 2;
        app->markDirty();
      } else if (ev.key == InputEvent::K_SPACE) {
        password.push_back(' ');
        app->markDirty();
      }
    }
  }
}

void WifiSetupScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
  c.fillScreen(theme::BG);
  theme::titleFont(c); c.setTextColor(theme::TEXT);
  c.setCursor(8, 20); c.print(i18n::tr(i18n::K_WIFI_SETUP));
  theme::bodyFont(c);
  if (state == SCANNING) {
    theme::drawText(c, i18n::tr(i18n::K_SCANNING), 8, 40, theme::META, &fonts::lgfxJapanGothicP_12);
    ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
    return;
  }
  if (state == LIST) {
    if (ssids.empty()) {
      theme::drawText(c, i18n::tr(i18n::K_NO_RESULTS), 8, 40, theme::META, &fonts::lgfxJapanGothicP_12);
    }
    int y = 40;
    for (size_t i = 0; i < ssids.size() && i < 8; ++i) {
      const bool focused = ((int)i == sel);
      if (focused) c.fillRoundRect(4, y - 2, 312, 16, 3, theme::FOCUS);
      theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, ssids[i], 296), 8, y,
                      focused ? theme::ACCENT : theme::TEXT, &fonts::lgfxJapanGothicP_12);
      y += 16;
    }
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_NEXT)},
                           {"R", i18n::tr(i18n::K_LBL_RESCAN)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
  } else if (state == PASSWORD) {
    if (!ssids.empty()) {
      theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, ssids[sel], 296), 8, 40,
                      theme::TEXT, &fonts::lgfxJapanGothicP_12);
    }
    theme::drawText(c, std::string(i18n::tr(i18n::K_WIFI_PASSWORD)) + ":", 8, 60, theme::META, &fonts::lgfxJapanGothicP_12);
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, password, 296), 8, 80,
                    theme::TEXT, &fonts::lgfxJapanGothicP_12);
    theme::drawText(c, "_", 8 + c.textWidth(password.c_str()), 80, theme::TEXT, &fonts::lgfxJapanGothicP_12);
    ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_CONNECT)}, {"Backspace", i18n::tr(i18n::K_LBL_DELETE)},
                           {"Esc", i18n::tr(i18n::K_LBL_BACK_ESC)}});
  } else if (state == CONNECTING) {
    theme::drawText(c, i18n::tr(i18n::K_WIFI_CONNECTING), 8, 40, theme::TEXT, &fonts::lgfxJapanGothicP_12);
    ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_CONNECT)}, {"Backspace", i18n::tr(i18n::K_LBL_DELETE)},
                           {"Esc", i18n::tr(i18n::K_LBL_BACK_ESC)}});
  }
  if (!status.empty()) {
    theme::drawText(c, status, 8, 180, theme::META, &fonts::lgfxJapanGothicP_12);
  }
}
