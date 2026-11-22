#include "screens/server_setup.h"
#include "core/settings.h"
#include "core/i18n.h"
#include "core/app.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "hal/input.h"
#include "core/log.h"
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string>
#include <map>
#include <vector>
#include "net/http.h"

namespace {
// Stack for the connection test: it performs a TLS handshake, which needs the
// same 16 KB as the API and thumbnail workers (8 KB overflowed in that path).
constexpr uint32_t kTestStack = 16384;

struct TestJob {
  std::string url, key, hl, gl;
  std::shared_ptr<bool> alive;
  ServerSetupScreen* self;
};

bool testConnection(const std::string& base, const std::string& key, const std::string& hl, const std::string& gl, std::string& msg) {
  if (WiFi.status() != WL_CONNECTED) { msg = i18n::tr(i18n::K_NO_WIFI); return false; }
  std::string u = base;
  while (!u.empty() && u.back() == '/') u.pop_back();
  u += "/api.cgi/init";
  std::map<std::string,std::string> hdrs;
  hdrs["X-PT-Key"] = key;
  hdrs["X-PT-Hl"] = hl;
  hdrs["X-PT-Gl"] = gl;
  std::vector<uint8_t> body;
  net::http::Response resp;
  std::string err;
  if (!net::http::request("GET", u, hdrs, body, resp, err, 64*1024, 15000)) {
    msg = i18n::tr(i18n::K_CONNECTION_FAIL); return false;
  }
  bool ok = (resp.status >= 200 && resp.status < 300);
  net::http::freeResponse(resp);
  if (ok) { msg = i18n::tr(i18n::K_CONNECTION_OK); return true; }
  msg = i18n::tr(i18n::K_CONNECTION_FAIL);
  return false;
}
}

ServerSetupScreen::~ServerSetupScreen() { *alive = false; }

void ServerSetupScreen::onEnter() {
  url = settings::baseUrl();
  key = settings::accessKey();
  hl = settings::hl();
  gl = settings::gl();
  if (hl.empty()) hl = "ja";
  if (gl.empty()) gl = "JP";
  field = F_URL;
  status.clear();
}

void ServerSetupScreen::onLeave() {
  *alive = false;
  wd.stop();
  if (testing) app->setBusy(false);
  testing = false;
}

void ServerSetupScreen::saveAll() {
  settings::setBaseUrl(url);
  settings::setAccessKey(key);
  settings::setHl(hl);
  settings::setGl(gl);
}

void ServerSetupScreen::startTest() {
  if (testing) return;
  testing = true;
  wd.start();
  app->setBusy(true);
  status.clear();
  app->markDirty();
  // Copy everything the task needs: the screen may be left while it runs.
  auto* job = new TestJob{url, key, hl, gl, alive, this};
  if (xTaskCreate([](void* pv) {
        auto* j = static_cast<TestJob*>(pv);
        std::string msg;
        testConnection(j->url, j->key, j->hl, j->gl, msg);
        std::shared_ptr<bool> alive = j->alive;
        ServerSetupScreen* self = j->self;
        delete j;
        if (g_app) {
          g_app->post([alive, self, msg]() {
            if (!*alive) return;
            self->status = msg;
            self->testing = false;
            self->wd.stop();
            if (g_app) g_app->setBusy(false);
            if (g_app) g_app->markDirty();
          });
        }
        vTaskDelete(nullptr);
      }, "testConn", kTestStack, job, 1, nullptr) != pdPASS) {
    delete job;
    testing = false;
    wd.stop();
    app->setBusy(false);
    status = i18n::tr(i18n::K_CONNECTION_FAIL);
  }
}

void ServerSetupScreen::tick() {
  if (testing && wd.expired()) {
    // The task keeps running; its late result is ignored while the flag is off.
    testing = false;
    wd.stop();
    app->setBusy(false);
    status = i18n::tr(i18n::K_TIMEOUT);
    app->markDirty();
  }
}

void ServerSetupScreen::onEvent(const InputEvent& ev) {
  if (ev.type == InputEvent::Key && ev.key == InputEvent::K_DOWN) {
    field = (Field)((field + 1) % 4); app->markDirty(); return;
  }
  if (ev.type == InputEvent::Key && ev.key == InputEvent::K_UP) {
    field = (Field)((field + 3) % 4); app->markDirty(); return;
  }
  if (ev.type == InputEvent::Key && ev.key == InputEvent::K_ESC) {
    saveAll();
    app->pop();
    return;
  }
  std::string* target = nullptr;
  if (field == F_URL) target = &url;
  else if (field == F_KEY) target = &key;
  else if (field == F_HL) target = &hl;
  else target = &gl;
  if (ev.type == InputEvent::Char) {
    target->push_back(ev.ch);
    app->markDirty();
    return;
  }
  if (ev.type != InputEvent::Key) return;
  switch (ev.key) {
    case InputEvent::K_BACKSPACE:
      if (!target->empty()) {
        target->pop_back();
        app->markDirty();
      } else {
        // Empty field: Back leaves the screen.
        app->pop();
      }
      return;
    case InputEvent::K_SPACE:
      target->push_back(' ');
      app->markDirty();
      return;
    case InputEvent::K_ENTER:
      saveAll();
      app->toast(i18n::tr(i18n::K_TOAST_SAVED));
      app->markDirty();
      return;
    case InputEvent::K_TAB:
      startTest();
      return;
    default:
      return;
  }
}

void ServerSetupScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
  c.fillScreen(theme::BG);
  theme::titleFont(c); c.setTextColor(theme::TEXT);
  c.setCursor(8, 18); c.print(i18n::tr(i18n::K_SERVER_SETUP));
  theme::bodyFont(c);
  const char* labels[4] = { i18n::tr(i18n::K_SERVER_URL), i18n::tr(i18n::K_ACCESS_KEY), i18n::tr(i18n::K_HL), i18n::tr(i18n::K_GL) };
  std::string* vals[4] = {&url,&key,&hl,&gl};
  int y = 40;
  for (int i = 0; i < 4; ++i) {
    const int rowY = y - 2;
    const int rowH = 14;
    if (i == field) {
      // Focused-row highlight stays inside the content area; it must never
      // reach the status bar / battery pill in the top-right corner.
      c.fillRoundRect(4, rowY, 312, rowH, 4, theme::FOCUS);
      c.setTextColor(theme::ACCENT);
    } else {
      c.setTextColor(theme::TEXT);
    }
    c.setCursor(8, y); c.print(labels[i]); c.print(": ");
    c.setTextColor(theme::TEXT);
    // Clip to the row so a long value cannot paint over the status bar.
    c.setClipRect(4, rowY, 312, rowH);
    // Shared, font-aware end-ellipsis: never a byte-based substr() that can
    // eat "https:" or cut a UTF-8 code point in half.
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, *vals[i], 290),
                    (int)c.getCursorX(), y, theme::TEXT, &fonts::lgfxJapanGothicP_12);
    c.clearClipRect();
    y += 16;
  }
  if (!status.empty()) {
    theme::drawText(c, status, 8, 144, theme::TEXT, &fonts::lgfxJapanGothicP_12);
  }
  ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_SAVE)}, {"Tab", i18n::tr(i18n::K_LBL_TEST)},
                         {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
