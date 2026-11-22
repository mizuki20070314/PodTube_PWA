#include <Arduino.h>
#include "hal/board.h"
#include "hal/power.h"
#include "hal/display.h"
#include "hal/input.h"
#include "hal/audio_out.h"
#include "hal/sdcard.h"
#include "core/storage.h"
#include "core/settings.h"
#include "core/account.h"
#include "core/wifi_mgr.h"
#include "core/jst_clock.h"
#include "core/i18n.h"
#include "core/app.h"
#include "ui/theme.h"
#include "screens/wifi_setup.h"
#include "screens/server_setup.h"
#include "screens/hwtest.h"
#include "screens/home.h"
#include "core/nav.h"
#include "config.h"
#include "net/api.h"
#include "net/thumbs.h"
#include "player/player.h"
#include "player/download.h"
#include "core/log.h"
#include <memory>

// Arduino-ESP32 3.x gives loopTask only 8 KB by default; screen drawing on the
// loop stack can overflow it. Give it the same 16 KB headroom as the workers.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

static App app;

// Report loopTask stack headroom once a minute so the board can confirm the
// enlarged loop stack is actually in effect and no screen drawer is overflowing.
static void logLoopStackHwmOnce_() {
  static unsigned long last = 0;
  unsigned long now = millis();
  if (now - last < 60000) return;
  last = now;
  UBaseType_t words = uxTaskGetStackHighWaterMark(NULL);
  LOGI("loopTask: stack high-water-mark %u words (%u bytes free)",
       (unsigned)words, (unsigned)(words * sizeof(StackType_t)));
}

// --- Serial test hooks -----------------------------------------------------
// tools/device_test.py and tools/screenshot.py drive the board over USB serial.
// Each line is one command. The reply is "OK <line>" once the command has run,
// or "ERR <VERB> <reason>". Injected keys use the same queue as the hardware
// keyboard, and the screens handle them before OK is printed.
//   KEY <name|char>            one key (no reply)
//   KEYS <name|char> ...       several keys in order, at most 24
//   TEXT <printable ASCII>     one Char per character; spaces become SPACE keys
//   OPEN <videoId>             nav::openVideo
//   NAV home|search|library|settings
//   SEARCH <query>             nav::openSearchResults

// Only App::tick() drains the 64-slot input queue. Pump the UI while the queue
// is full, so a long TEXT or KEYS line does not lose keys in xQueueSend.
static void injectPumped(const InputEvent& ev) {
  QueueHandle_t q = input::queue();
  for (int i = 0; q && uxQueueSpacesAvailable(q) == 0 && i < 1000; ++i) {
    app.tick();
    delay(2);
  }
  input::inject(ev);
}

// Run the screens until the queue is empty, so an OK reply means the keys were handled.
static void drainInputQueue() {
  QueueHandle_t q = input::queue();
  for (int i = 0; q && uxQueueMessagesWaiting(q) > 0 && i < 1000; ++i) {
    app.tick();
    delay(2);
  }
}

static void replyOk(const String& cmd) {
  Serial.print("OK ");
  Serial.println(cmd);
}

static void replyErr(const char* verb, const String& why) {
  Serial.print("ERR ");
  Serial.print(verb);
  Serial.print(" ");
  Serial.println(why);
}

// One key token: a single character (Char event) or a key name (Key event).
// Returns false for an unknown name.
static bool parseKeyToken(const String& tok, InputEvent& ev) {
  if (tok.length() == 1) {
    ev.type = InputEvent::Char;
    ev.ch = tok.charAt(0);
    return true;
  }
  String u = tok;
  u.toUpperCase();
  ev.type = InputEvent::Key;
  if (u == "UP") ev.key = InputEvent::K_UP;
  else if (u == "DOWN") ev.key = InputEvent::K_DOWN;
  else if (u == "LEFT") ev.key = InputEvent::K_LEFT;
  else if (u == "RIGHT") ev.key = InputEvent::K_RIGHT;
  else if (u == "CLICK") ev.key = InputEvent::K_CLICK;
  else if (u == "ENTER") ev.key = InputEvent::K_ENTER;
  else if (u == "BACKSPACE" || u == "BACK") ev.key = InputEvent::K_BACKSPACE;
  else if (u == "SPACE") ev.key = InputEvent::K_SPACE;
  else if (u == "TAB") ev.key = InputEvent::K_TAB;
  else if (u == "ESC") ev.key = InputEvent::K_ESC;
  else if (u == "SHIFT") ev.key = InputEvent::K_SHIFT;
  else if (u == "SYM") ev.key = InputEvent::K_SYM;
  else if (u == "MIC") ev.key = InputEvent::K_MIC;
  else { ev.type = InputEvent::None; return false; }
  return true;
}

static void cmdKeys(const String& cmd, const String& arg) {
  static const int kMaxKeys = 24;
  InputEvent evs[kMaxKeys];
  int n = 0;
  int len = arg.length();
  int start = 0;
  while (start < len) {
    int sp = arg.indexOf(' ', start);
    if (sp < 0) sp = len;
    String tok = arg.substring(start, sp);
    tok.trim();
    start = sp + 1;
    if (tok.length() == 0) continue;
    if (n == kMaxKeys) { replyErr("KEYS", "more than 24 keys"); return; }
    if (!parseKeyToken(tok, evs[n])) { replyErr("KEYS", "unknown key " + tok); return; }
    ++n;
  }
  if (n == 0) { replyErr("KEYS", "no keys"); return; }
  for (int i = 0; i < n; ++i) injectPumped(evs[i]);
  drainInputQueue();
  replyOk(cmd);
}

static void cmdText(const String& cmd, const String& text) {
  int len = text.length();
  if (len == 0) { replyErr("TEXT", "missing text"); return; }
  for (int i = 0; i < len; ++i) {
    uint8_t c = (uint8_t)text.charAt(i);
    if (c < 0x20 || c > 0x7E) {
      Serial.printf("ERR TEXT byte %d is not printable ASCII (0x%02X)\n", i, (unsigned)c);
      return;
    }
  }
  for (int i = 0; i < len; ++i) {
    char c = text.charAt(i);
    InputEvent ev;
    if (c == ' ') {
      ev.type = InputEvent::Key;
      ev.key = InputEvent::K_SPACE;
    } else {
      ev.type = InputEvent::Char;
      ev.ch = c;
      ev.shift = (c >= 'A' && c <= 'Z');   // as the keyboard driver sets it
    }
    injectPumped(ev);
  }
  drainInputQueue();
  replyOk(cmd);
}

static void handleSerial() {
  if (!Serial.available()) return;
  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  if (cmd == "SHOT") {
    auto& buf = display::buffer();
    Serial.printf("SHOT %d %d 2\n", board::LCD_W, board::LCD_H);
    Serial.write((const uint8_t*)buf.getBuffer(), board::LCD_W * board::LCD_H * 2);
    Serial.flush();
    return;
  }
  if (cmd == "STATE") {
    Serial.printf("STATE wifi=%d busy=%d stack=%u screen=%s heap=%lu psram=%lu\n",
      wifi_mgr::connected(), app.busy(), (unsigned)app.stackSize(),
      app.screenName(), ESP.getFreeHeap(), ESP.getFreePsram());
    return;
  }
  if (cmd.startsWith("API ") || cmd.startsWith("HTTPGET ") || cmd.startsWith("THUMB ")) {
    net::debugCommand(std::string(cmd.c_str()));
    return;
  }
  if (cmd == "VSWAP" || cmd.startsWith("VSWAP ")) {
    // A/B toggle for the video push pixel byte order. 0 = correct rgb565_t
    // (LGFX byteswaps to swap565 wire), 1 = legacy uint16_t (no byteswap).
    String arg = cmd.length() > 5 ? cmd.substring(5) : String("");
    arg.trim();
    if (arg.length() > 0) player::setVideoSwap(arg.toInt() != 0);
    LOGI("VSWAP=%d video pixel push=%s", player::videoSwap() ? 1 : 0,
      player::videoSwap() ? "legacy uint16_t (no wire byteswap)"
                          : "rgb565_t (LGFX byteswaps to swap565 wire)");
    return;
  }
  if (cmd.startsWith("KEY ")) {
    String arg = cmd.substring(4);
    arg.trim();
    InputEvent ev;
    if (parseKeyToken(arg, ev)) input::inject(ev);
    return;
  }

  // Serial test hooks (see the comment above injectPumped).
  int sp = cmd.indexOf(' ');
  String verb = (sp < 0) ? cmd : cmd.substring(0, sp);
  String arg = (sp < 0) ? String("") : cmd.substring(sp + 1);
  arg.trim();
  if (verb == "KEYS") { cmdKeys(cmd, arg); return; }
  if (verb == "TEXT") { cmdText(cmd, (sp < 0) ? String("") : cmd.substring(sp + 1)); return; }
  if (verb == "OPEN") {
    if (arg.length() == 0) { replyErr("OPEN", "missing video id"); return; }
    nav::openVideo(std::string(arg.c_str()));
    replyOk(cmd);
    return;
  }
  if (verb == "NAV") {
    String screen = arg;
    screen.toLowerCase();
    if (screen == "home") nav::goHome();
    else if (screen == "search") nav::openSearch();
    else if (screen == "library") nav::openLibrary();
    else if (screen == "settings") nav::openSettings();
    else { replyErr("NAV", "unknown screen " + arg); return; }
    replyOk(cmd);
    return;
  }
  if (verb == "SEARCH") {
    if (arg.length() == 0) { replyErr("SEARCH", "missing query"); return; }
    nav::openSearchResults(std::string(arg.c_str()));
    replyOk(cmd);
    return;
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  LOGI("boot: power init");
  power::init();
  LOGI("boot: display init");
  display::init();
  // Apply the stored backlight level through the panel's Light_PWM only.
  display::setBrightness(power::backlight());
#if DISPLAY_SELF_TEST
  // Direct-to-panel colour test so the conductor can see on hardware whether
  // SPI ever reaches the ST7789. Runs even if display::init() failed.
  display::selfTest();
#endif
  LOGI("boot: input init");
  input::init();
  LOGI("boot: storage init");
  storage::init();
  LOGI("boot: settings init");
  settings::init();
  account::init();
  LOGI("boot: account init");
  input::setTouchTransform(settings::touchSwapXY(), settings::touchInvertX(), settings::touchInvertY());
  i18n::init();
  if (settings::hl() == "en") i18n::setLang(i18n::LANG_EN); else i18n::setLang(i18n::LANG_JA);
  LOGI("boot: i18n init (%s)", settings::hl().c_str());
  // Promote the compile-time Wi-Fi network to top priority BEFORE the manager
  // starts its first (immediate) connection attempt. NVS may still hold an old
  // network from a previous config; keep it as a fallback but put the current
  // PODTUBE_WIFI_SSID first. Credentials are never logged.
  if (strlen(PODTUBE_WIFI_SSID) > 0) {
    settings::upsertWifiNetwork({PODTUBE_WIFI_SSID, PODTUBE_WIFI_PASSWORD}, true);
  }
  // Japan time for every clock read from here on: localtime() is UTC until TZ is set.
  jst::initTimeZone();
  wifi_mgr::init();
  // NTP is handled inside wifi_mgr (configTzTime); nothing else to init.
  LOGI("boot: audio init");
  audio_out::begin(settings::audioRate() ? settings::audioRate() : 22050);
  audio_out::setVolume(settings::volume());

  // Apply saved brightness / keyboard backlight.
  display::setBrightness(settings::brightness());
  input::setKeyboardBacklight(settings::kbdBacklight());

  LOGI("boot: api init");
  net::Api::init();
  LOGI("boot: thumbs init");
  net::thumbs::init();
  LOGI("boot: player init");
  player::Player::instance().init();
  player::download::init();

  // Mount SD card if present.
  LOGI("boot: SD mount");
  sdcard::mount();

  LOGI("boot: app init");
  app.init();
  // First boot flow.
  // Screens are owned by the stack; pass unique_ptrs.
  // Wi-Fi seeding/upsert already happened above, before wifi_mgr::init().
  auto nets = settings::wifiNetworks();
  // Seed the server config from compile-time defaults on a wiped NVS.
  // Only fill values that are actually unset, so manual edits in ServerSetup
  // are never overwritten. baseUrl is stored verbatim (full https:// URL).
  if (strlen(PODTUBE_BASE_URL) > 0 && !settings::hasBaseUrl())
    settings::setBaseUrl(PODTUBE_BASE_URL);
  if (strlen(PODTUBE_ACCESS_KEY) > 0 && !settings::hasAccessKey())
    settings::setAccessKey(PODTUBE_ACCESS_KEY);
  if (strlen(PODTUBE_HL) > 0 && !settings::hasHl())
    settings::setHl(PODTUBE_HL);
  if (strlen(PODTUBE_GL) > 0 && !settings::hasGl())
    settings::setGl(PODTUBE_GL);

  if (nets.empty()) {
    app.push(std::make_unique<WifiSetupScreen>());
  } else if (settings::accessKey().empty()) {
    app.push(std::make_unique<ServerSetupScreen>());
  } else {
    app.push(std::make_unique<HomeScreen>());
  }
  // Uncomment to jump to hw test: app.push(&hwScreen);
}

void loop() {
  handleSerial();
  logLoopStackHwmOnce_();
  app.tick();
  delay(5);
}