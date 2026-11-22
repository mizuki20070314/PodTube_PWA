#include "core/app.h"
#include "hal/display.h"
#include "hal/input.h"
#include "hal/power.h"
#include "core/jst_clock.h"
#include "ui/battery_icon.h"
#include "core/wifi_mgr.h"
#include "core/i18n.h"
#include "core/settings.h"
#include "core/log.h"
#include "ui/theme.h"
#include "ui/format.h"
#include "ui/spinner.h"
#include "screens/home.h"
#include <freertos/semphr.h>
#include <time.h>
#include <cmath>
#include <cstring>
#include <exception>

App* g_app = nullptr;

namespace {
// Status bar (y 0..15). The clock is at x 4, the Wi-Fi bars at x 46 (6 px further right than
// before). The now-playing title starts at x 72 and stops before the battery text. The battery
// text ends at x 276, 4 px before the battery icon (x 280, ui/battery_icon.h), which is not moved.
constexpr int kClockX = 4;
constexpr int kWifiX = 46;
constexpr int kNowPlayingX = 72;
constexpr int kBatteryTextRight = battery_icon::kX - 4;
constexpr int kTitleGap = 8;   // between the title and the battery text

// Wi-Fi bars for the signal strength: 0 when not connected.
int wifiBars() {
    if (!wifi_mgr::connected()) return 0;
    const int rssi = wifi_mgr::rssi();
    if (rssi > -55) return 4;
    if (rssi > -65) return 3;
    if (rssi > -75) return 2;
    return 1;
}

// The status bar's contents on any LovyanGFX target: the framebuffer (drawStatusBar) or the LCD
// (drawOverlayNow). `measure` is the sprite the text widths are taken from.
template <typename D>
void drawStatusItems(D& d, lgfx::LGFX_Sprite& measure, const std::string& nowPlaying) {
    const lgfx::IFont* f = &fonts::lgfxJapanGothicP_12;
    // One battery read per frame: each read also moves the smoothing and the charge detector.
    const uint8_t pct = power::batteryPercent();
    const bool charging = power::isCharging();
    const std::string bat = ui::fmt::batteryText(pct);   // "85%", in 5 % steps

    measure.setFont(f);
    const int batX = kBatteryTextRight - measure.textWidth(bat.c_str());
    // Sized for the widest text, so the title does not move as the level changes.
    const int titleMax = kBatteryTextRight - measure.textWidth("100%") - kTitleGap - kNowPlayingX;

    d.setFont(f);
    d.setTextDatum(textdatum_t::top_left);

    char buf[16];
    jst::formatNow(buf, sizeof(buf));   // JST "HH:MM"; "--:--" until NTP has synced
    d.setTextColor(theme::META);
    d.drawString(buf, kClockX, 2);

    const int bars = wifiBars();
    for (int i = 0; i < 4; ++i) {
        const int h = 4 + i * 3;
        d.fillRect(kWifiX + i * 6, 12 - h, 4, h, (i < bars) ? theme::WHITE : theme::INACTIVE);
    }

    // Fitted to a pixel width and filtered for the font (no byte cut).
    if (!nowPlaying.empty()) {
        const std::string line = theme::fitText(measure, f, "\xE2\x96\xB6 " + nowPlaying, titleMax); // ▶
        d.setTextColor(theme::TEXT);
        d.drawString(line.c_str(), kNowPlayingX, 2);
    }

    // Battery: the level as text, then the icon. White; yellow-green while charging.
    d.setTextColor(charging ? theme::CHARGE : theme::WHITE);
    d.drawString(bat.c_str(), batX, 2);
    battery_icon::draw(d, pct, charging);
}

// Busy spinner: a ring of dots in the bottom right corner, above the footer rule (y 223).
constexpr int kSpinX = 292, kSpinY = 200;   // its square: 20 x 20, the ring centred in it
constexpr uint32_t kSpinIntervalMs = 90;    // about 11 frames a second
} // namespace

App::App() { g_app = this; }

void App::init() {
  g_app = this;
  postMutex_ = xSemaphoreCreateMutex();
}

lgfx::LGFX_Sprite& App::canvas() { return display::buffer(); }

void App::push(std::unique_ptr<Screen> s) {
  if (!s) return;
  const char* name = s->name();
  // The covered screen learns that it is no longer on top before the new one
  // is drawn (the watch screen hands the picture over here).
  if (!stack_.empty()) stack_.back()->onPause();
  Screen* raw = s.get();
  raw->app = this;
  stack_.push_back(std::move(s));
  LOGI("push %s (stack=%u)", name, (unsigned)stack_.size());
  raw->onEnter();
  markDirty();
}

void App::pop() {
  if (stack_.empty()) return;
  // The UI must always have a live screen. An empty stack means no screen
  // receives onEvent() -- so even the global 'h' shortcut is dead -- and the
  // display goes black. Backing out of the root is therefore a no-op; if a
  // non-Home screen somehow ended up as the only entry, swap it for Home.
  if (stack_.size() == 1) {
    const char* rootName = stack_.back()->name();
    if (std::string(rootName) == "HomeScreen") {
      LOGI("pop %s ignored (root, stack=1)", rootName);
      markDirty();
      return;
    }
    LOGI("pop %s (last screen) -> replace with HomeScreen", rootName);
    replace(std::make_unique<HomeScreen>());
    return;
  }
  const char* name = stack_.back()->name();
  stack_.back()->onLeave();
  // Keep the object alive until this tick is over: the caller may still be
  // inside one of its methods.
  dying_.push_back(std::move(stack_.back()));
  stack_.pop_back();
  LOGI("pop %s (stack=%u)", name, (unsigned)stack_.size());
  if (!stack_.empty()) {
    // Only onResume(): the revealed screen keeps its state and playback.
    LOGI("resume %s", stack_.back()->name());
    stack_.back()->onResume();
  }
  markDirty();
}

void App::replace(std::unique_ptr<Screen> s) {
  const char* old = stack_.empty() ? "none" : stack_.back()->name();
  const char* name = s ? s->name() : "null";
  if (!stack_.empty()) {
    stack_.back()->onLeave();
    dying_.push_back(std::move(stack_.back()));
    stack_.pop_back();
  }
  if (s) {
    Screen* raw = s.get();
    raw->app = this;
    stack_.push_back(std::move(s));
    LOGI("replace %s -> %s (stack=%u)", old, name, (unsigned)stack_.size());
    raw->onEnter();
  }
  markDirty();
}

Screen* App::top() const { return stack_.empty() ? nullptr : stack_.back().get(); }
size_t App::stackSize() const { return stack_.size(); }
const char* App::screenName() const { return top() ? top()->name() : "none"; }

void App::post(std::function<void()> cb) {
  if (!cb) return;
  if (postMutex_) xSemaphoreTake((SemaphoreHandle_t)postMutex_, portMAX_DELAY);
  postQueue_.push_back(std::move(cb));
  if (postMutex_) xSemaphoreGive((SemaphoreHandle_t)postMutex_);
}

void App::setExclusiveDisplay(bool on) { exclusive_ = on; markDirty(); }
bool App::exclusiveDisplay() const { return exclusive_; }
void App::drawOverlayNow() {
  // The status bar is drawn straight to the LCD while the video owns the panel.
  display::busLock();
  auto& dev = display::device();
  dev.fillRect(0, 0, 320, 16, theme::SURFACE);
  drawStatusItems(dev, canvas(), now_playing_);
  display::busUnlock();
}

void App::setNowPlaying(const std::string& t) { now_playing_ = t; markDirty(); }
const std::string& App::nowPlaying() const { return now_playing_; }

void App::toast(const std::string& msg, uint32_t ms) {
  toast_msg_ = msg; toast_until_ = millis() + ms; markDirty();
}
void App::showModal(const std::string& title, const std::string& body) {
  modal_ = true; modal_title_ = title; modal_body_ = body; markDirty();
}
void App::closeModal() { modal_ = false; markDirty(); }
bool App::modalOpen() const { return modal_; }
void App::setBusy(bool b) { busy_ = b; markDirty(); }
bool App::busy() const { return busy_; }
void App::markDirty() { dirty_ = true; }
bool App::dirty() const { return dirty_; }

void App::tick() {
  wifi_mgr::tick();

  // Wild-write canaries around the static LGFX globals. Checked every 5 s so a
  // corruption of g_lcd._panel._bus (NULL -> EXCVADDR 0x1c in Bus_SPI::wait_spi)
  // is reported immediately with the exact guard words that changed.
  {
    static uint32_t s_lastCanaryCheck = 0;
    if (millis() - s_lastCanaryCheck >= 5000) {
      s_lastCanaryCheck = millis();
      if (!display::canariesOk()) {
        LOGE("CANARY: LGFX globals corrupted (screen=%s) -- see per-word dump below",
             screenName());
        display::logCanaryCorruption();
      }
    }
  }

  // drain posted callbacks
  std::vector<std::function<void()>> cbs;
  if (postMutex_) xSemaphoreTake((SemaphoreHandle_t)postMutex_, portMAX_DELAY);
  cbs.swap(postQueue_);
  if (postMutex_) xSemaphoreGive((SemaphoreHandle_t)postMutex_);
  for (auto& cb : cbs) cb();

  // clock minute tracking (cheap: mark dirty only on minute change)
  struct tm ti;
  if (jst::localNow(ti)) {
    int m = ti.tm_hour * 60 + ti.tm_min;
    if (m != lastMinute_) { lastMinute_ = m; markDirty(); }
  }

  // Defensive: if the stack is ever empty, no screen receives onEvent() (so
  // the global 'h' shortcut cannot fire) and the display is blank. Re-seed a
  // fresh Home before draining the input queue so keys are never dead.
  if (stack_.empty()) {
    LOGI("app: empty stack detected -> re-push HomeScreen");
    push(std::make_unique<HomeScreen>());
  }

  // Input is handled by its own FreeRTOS task; events are drained from the queue here.
  InputEvent ev;
  bool gotEvent = false;
  while (input::getEvent(ev)) {
    gotEvent = true;
    if (modal_) {
      // An open dialog owns the keys; Enter, Click, Backspace or ESC closes it.
      if (ev.type == InputEvent::Key &&
          (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER ||
           ev.key == InputEvent::K_BACKSPACE || ev.key == InputEvent::K_ESC)) {
        closeModal();
      }
      continue;
    }
    if (top()) top()->onEvent(ev);
  }
  if (top()) top()->tick();

  if (toast_until_ && millis() > toast_until_) { toast_msg_.clear(); toast_until_ = 0; markDirty(); }
  if (gotEvent) markDirty();

  // Safety net: if dirty_ was ever lost (e.g. an aborted frame cleared it
  // without a successful push), force a full redraw within 5 s so the back
  // buffer can never stay in a half-drawn / uniform state indefinitely.
  if (lastDraw_ && millis() - lastDraw_ > 5000) markDirty();

#ifdef PODTUBE_SIM
  bool willDraw = dirty_;
#else
  bool willDraw = dirty_ && !exclusive_;
#endif
  if (willDraw) {
    drawFrame();
  } else {
    ++skipCount_;
    // Nothing else to draw: turn the busy spinner (its own square only).
    if (busy_ && !exclusive_) tickSpinner();
  }

  // Screens popped or replaced during this tick are destroyed only now.
  dying_.clear();

  // Throttled diagnostics: how many frames were drawn/skipped in the last 5 s.
  if (millis() - lastDrawLog_ >= 5000) {
    LOGI("drawFrame stats: drawn=%u skipped=%u screen=%s busy=%d exclusive=%d dirty=%d",
         (unsigned)drawCount_, (unsigned)skipCount_, screenName(),
         (int)busy_, (int)exclusive_, (int)dirty_);
    drawCount_ = 0;
    skipCount_ = 0;
    lastDrawLog_ = millis();
  }
}

void App::drawFrame() {
  auto& c = display::buffer();
  const char* name = screenName();
  // Sequence markers let the conductor see exactly how far a frame got. If a
  // screen draw aborts, the log stops at "filled" instead of "done".
  bool filled = false, statusbar = false, overlays = false;
  static uint32_t s_lastSeqLog = 0;
  bool seqLog = (millis() - s_lastSeqLog >= 5000);
  if (seqLog) {
    s_lastSeqLog = millis();
    LOGI("drawFrame: begin top=%s", name);
  }
  // This frame rewrites the whole back buffer: the spinner's saved pixels are stale until
  // drawBusy() takes new ones.
  spinSaved_ = false;
  try {
    // Always clear the whole back buffer first: a partial draw can otherwise
    // leave stale content on the LCD, which looks like a frozen/blank screen.
    c.fillScreen(theme::BG);
    filled = true;
    if (top()) top()->draw(c, true);
    drawStatusBar(c);
    statusbar = true;
    if (!toast_msg_.empty()) drawToast(c);
    if (modal_) drawModal(c);
    if (busy_ && !exclusive_) drawBusy(c);
    overlays = true;
    display::push();
    dirty_ = false;
    lastDraw_ = millis();
    ++drawCount_;
    if (seqLog) LOGI("drawFrame: top=%s filled=%d statusbar=%d overlays=%d done", name,
                     (int)filled, (int)statusbar, (int)overlays);
  } catch (const std::exception& e) {
    LOGE("drawFrame: exception on %s (filled=%d statusbar=%d overlays=%d): %s",
         name, (int)filled, (int)statusbar, (int)overlays, e.what());
    // Leave a known-good background rather than a half-drawn buffer.
    c.fillScreen(theme::BG);
    drawStatusBar(c);
    display::push();
    dirty_ = false;
  } catch (...) {
    LOGE("drawFrame: unknown exception on %s (filled=%d statusbar=%d overlays=%d)",
         name, (int)filled, (int)statusbar, (int)overlays);
    c.fillScreen(theme::BG);
    drawStatusBar(c);
    display::push();
    dirty_ = false;
  }
}

void App::drawStatusBar(lgfx::LGFX_Sprite& c) {
  c.fillRect(0, 0, 320, 16, theme::SURFACE);
  drawStatusItems(c, c, now_playing_);
}

void App::drawToast(lgfx::LGFX_Sprite& c) {
  // Above the footer rule (y 223), so a toast never sits on a screen's key hints.
  c.fillRoundRect(40, 196, 240, 24, 6, theme::DIVIDER);
  // theme::drawText sets font, colour and datum for this draw (a screen may have
  // changed any of them). The message can be server text: filtered and fitted to the box.
  theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, toast_msg_, 224), 48, 202,
                  theme::TEXT, &fonts::lgfxJapanGothicP_12);
}

void App::drawModal(lgfx::LGFX_Sprite& c) {
  c.fillRoundRect(40, 60, 240, 120, 8, theme::MODAL);
  theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, modal_title_, 224), 48, 68,
                  theme::TEXT, &fonts::lgfxJapanGothicP_12);
  theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, modal_body_, 224), 48, 90,
                  theme::TEXT, &fonts::lgfxJapanGothicP_12);
  theme::drawText(c, i18n::tr(i18n::K_CLOSE), 48, 160, theme::META, &fonts::lgfxJapanGothicP_12);
}

// The spinner is 8 dots on a ring, the head brightest and the tail fading (ui/spinner.h).
// A full frame draws it and keeps the screen under its square. Between frames tickSpinner()
// puts that screen back, turns the ring and sends only the square, so the rest of the screen
// is not redrawn.
void App::drawBusy(lgfx::LGFX_Sprite& c) {
    const auto* src = static_cast<const uint16_t*>(c.getBuffer());
    for (int r = 0; r < ui::spinner::kSize; ++r) {
        std::memcpy(&spinBg_[r * ui::spinner::kSize], src + (kSpinY + r) * board::LCD_W + kSpinX,
                    ui::spinner::kSize * sizeof(uint16_t));
    }
    spinSaved_ = true;
    spinLastMs_ = millis();
    drawSpinnerDots(c);
}

void App::drawSpinnerDots(lgfx::LGFX_Sprite& c) {
    const int cx = kSpinX + ui::spinner::kSize / 2;
    const int cy = kSpinY + ui::spinner::kSize / 2;
    for (int k = 0; k < ui::spinner::kDots; ++k) {
        const int a = ui::spinner::age(k, spinHead_);
        c.fillCircle(cx + ui::spinner::kDx[k], cy + ui::spinner::kDy[k], ui::spinner::kDotR,
                     ui::spinner::dotColour(a));
    }
}

void App::tickSpinner() {
    if (!spinSaved_) return;   // the last full frame drew no spinner
    if (millis() - spinLastMs_ < kSpinIntervalMs) return;
    spinLastMs_ = millis();
    spinHead_ = (spinHead_ + 1) % ui::spinner::kDots;
    auto& c = display::buffer();
    uint16_t* dst = static_cast<uint16_t*>(c.getBuffer());
    for (int r = 0; r < ui::spinner::kSize; ++r) {
        std::memcpy(dst + (kSpinY + r) * board::LCD_W + kSpinX, &spinBg_[r * ui::spinner::kSize],
                    ui::spinner::kSize * sizeof(uint16_t));
    }
    drawSpinnerDots(c);
    display::pushRect(kSpinX, kSpinY, ui::spinner::kSize, ui::spinner::kSize);
}
