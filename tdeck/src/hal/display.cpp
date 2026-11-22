#include "display.h"
#include "board.h"
#include <Arduino.h>
#include <freertos/semphr.h>
#include "core/colours.h"
#include "core/log.h"
#include <cstring>

// Panel write clock (Hz). 80 MHz: verified noise-free on this board by the user (2026-11-21).
// A video frame is 115 KB: at 80 MHz it takes about 12 ms of wire time (40 MHz: about 23 ms), and
// that time overlaps the decode (see DESIGN.md §5). 40 MHz remains available with
// -DPT_LCD_WRITE_HZ=40000000.
#ifndef PT_LCD_WRITE_HZ
#define PT_LCD_WRITE_HZ 80000000
#endif

// ---- LGFX device for T-Deck Plus ------------------------------------------------
// Mirrors the official LilyGO config from
// Xinyuan-LilyGO/LilyGo-display-library  src/LilyGo_T_Deck.h  (Arduino core 3.3.12)
// byte-for-byte where it matters: bus pins/host/mode/clocks, panel geometry and
// flags, and the PWM backlight *attached to the panel* (Light_PWM ch7 @ 44.1kHz).
class TDeckLGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI      _bus;
  lgfx::Light_PWM    _light;

public:
  // Exposed only so display::push() can log the Bus_SPI object address once;
  // useful to prove whether a LoadProhibited in Bus_SPI::wait_spi() came from a
  // clobbered _bus pointer (address changes / becomes NULL) or a bad register.
  const void* busAddress() const { return &_bus; }
  // Pointer the Panel actually uses for every SPI transfer. If a wild write
  // zeroes this, LGFXBase::pushImage -> Panel_LCD::write_bytes ->
  // Bus_SPI::writeBytes dereferences NULL and dies at EXCVADDR 0x1c.
  const void* panelBus() const { return (const void*)_panel.getBus(); }

  TDeckLGFX() {
    {
      auto cfg = _bus.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = 0;            // SPI_MODE0
      cfg.freq_write  = PT_LCD_WRITE_HZ;  // 40 MHz by default (see the macro above)
      cfg.freq_read   = 20000000;     // 20 MHz read
      cfg.spi_3wire   = false;        // 4-wire: separate MISO on GPIO38
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = board::SPI_SCK;  // 40
      cfg.pin_mosi    = board::SPI_MOSI; // 41
      cfg.pin_miso    = board::SPI_MISO; // 38
      cfg.pin_dc      = board::LCD_DC;   // 11
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs         = board::LCD_CS;   // 12
      cfg.pin_rst        = board::LCD_RST;  // -1 (no hardware reset)
      cfg.pin_busy       = -1;
      cfg.memory_width   = 240;
      cfg.memory_height  = 320;
      cfg.panel_width    = 240;
      cfg.panel_height   = 320;
      cfg.offset_x       = 0;
      cfg.offset_y       = 0;
      cfg.offset_rotation = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable       = false;
      // Verified on this T-Deck Plus by the user 2026-11-21: the LilyGo-display-library
      // value (false) gives a negative image on this panel, so inversion must be ON here.
      cfg.invert         = true;
      cfg.rgb_order      = false;
      cfg.dlen_16bit     = false;
      cfg.bus_shared     = true;      // shared with SD card on SPI2
      _panel.config(cfg);
    }
    {
      auto cfg = _light.config();
      cfg.pin_bl      = board::LCD_BL; // 42
      cfg.invert      = false;
      cfg.freq        = 44100;         // official: 44.1 kHz
      cfg.pwm_channel = 7;
      _light.config(cfg);
      // GPIO42 is driven ONLY by this Light_PWM. power:: must never ledcAttach it.
      _panel.setLight(&_light);
    }
    setPanel(&_panel);
  }

  // Official TDeck::init(): power up the rail / deassert unused CS first, let
  // the panel settle for 500 ms (it has no reset pin), then run LGFX init.
  bool init() {
    pinMode(39, OUTPUT); digitalWrite(39, HIGH); // SD CS
    pinMode(9,  OUTPUT); digitalWrite(9,  HIGH); // LoRa CS
    pinMode(10, OUTPUT); digitalWrite(10, HIGH); // peripheral power
    delay(500);
    return lgfx::LGFX_Device::init();
  }

  // Best-effort RDDID (0x04) read, mirroring lgfx autodetect::_read_panel_id().
  // Returns 0 when the panel does not answer. Never fatal.
  uint32_t readPanelId() {
    constexpr uint_fast8_t dlen = 8;
    uint32_t res = 0;
    _bus.beginTransaction();
    digitalWrite(board::LCD_CS, HIGH);
    _bus.writeCommand(0, dlen);
    _bus.wait();
    digitalWrite(board::LCD_CS, LOW);
    _bus.writeCommand(0x04, dlen);   // RDDID
    _bus.beginRead(1);
    for (size_t i = 0; i < 4; ++i) {
      res |= ((_bus.readData(dlen) >> (dlen - 8)) & 0xFF) << (i * 8);
    }
    _bus.endTransaction();
    digitalWrite(board::LCD_CS, HIGH);
    return res;
  }
};

namespace {
// ---- Wild-write canaries -------------------------------------------------
// These live in .bss immediately before/after the LGFX objects. The crash we
// are chasing dereferenced a NULL Bus_SPI* (EXCVADDR 0x1c = _spi_cmd_reg member
// offset), i.e. something zeroed the Panel's _bus pointer inside g_lcd. A wild
// write of that kind will almost certainly hit one of these guard words first.
// App::tick() checks them every 5 s and logs a dump if the pattern changes.
constexpr size_t kCanaryWords = 64;
constexpr uint32_t kCanaryPattern = 0xA5A5C3C3u;
uint32_t g_canaryBefore[kCanaryWords];
TDeckLGFX g_lcd;
lgfx::LGFX_Sprite g_buf(&g_lcd);
bool g_dirty = true;
SemaphoreHandle_t g_busMutex = nullptr;
uint32_t g_canaryAfter[kCanaryWords];
// True when the sprite stores swap565 (checked in init()). Selects the pointer type
// used to send sprite rows to the panel without conversion.
bool g_spriteSwap = true;

void fillCanaries() {
  for (size_t i = 0; i < kCanaryWords; ++i) {
    g_canaryBefore[i] = kCanaryPattern ^ (uint32_t)i;
    g_canaryAfter[i]  = kCanaryPattern ^ (uint32_t)(i + kCanaryWords);
  }
}
bool canaryBlockOk(const uint32_t* w, uint32_t base) {
  for (size_t i = 0; i < kCanaryWords; ++i) {
    if (w[i] != (kCanaryPattern ^ (uint32_t)(i + base))) return false;
  }
  return true;
}
} // namespace

namespace display {
void init() {
  fillCanaries();
  g_busMutex = xSemaphoreCreateMutex();

  // Check the return value: an ignored failed init() was the original reason
  // the app ran happily against a panel that had never been brought up.
  bool ok = g_lcd.init();
  uint32_t id = ok ? g_lcd.readPanelId() : 0;
  LOGI("display: init=%s id=0x%08lx", ok ? "ok" : "err", (unsigned long)id);
  if (!ok) LOGE("display: init() returned false; continuing for diagnosis");
  // Make the configured pixel conventions visible in every session (from
  // display.h, not a guess in the log call).
  LOGI("display: sprite=%s panel=%s", kSpritePixelFormat, kPanelPixelFormat);

  g_lcd.setRotation(1); // landscape 320x240
  g_lcd.setBrightness(128); // overwritten by main.cpp with power::backlight()

  // Back buffer in PSRAM (SHOT tool reads this, not the panel).
  g_buf.setColorDepth(16);
  g_buf.setPsram(true);
  g_buf.createSprite(board::LCD_W, board::LCD_H);

  // Byte-order probe (see display.h). The UI colour path (uint16_t, as the theme
  // uses) and the JPEG path (rgb565_t) must store the theme background the same
  // way, and the sprite format decides whether rows can go to the panel unconverted.
  {
    g_buf.fillScreen(colours::BG);
    const uint8_t* b = static_cast<const uint8_t*>(g_buf.getBuffer());
    const bool uiSwap = (b[0] == 0x08 && b[1] == 0x61);
    uint16_t native = colours::BG;
    g_buf.pushImage(0, 0, 1, 1, (const lgfx::rgb565_t*)&native);
    const bool jpegSwap = (b[0] == 0x08 && b[1] == 0x61);
    g_spriteSwap = uiSwap;
    LOGI("display: sprite storage %s (uint16_t path %s, rgb565_t path %s)",
         uiSwap ? "swap565" : "native", uiSwap ? "ok" : "native",
         jpegSwap ? "ok" : "native");
    if (uiSwap != jpegSwap) {
      LOGE("display: uint16_t and rgb565_t writes disagree; video colours would be wrong");
    }
  }
  g_buf.fillScreen(TFT_BLACK);
  g_dirty = true;
}

lgfx::LGFX_Device& device() { return g_lcd; }
lgfx::LGFX_Sprite& buffer() { return g_buf; }

bool isDirty() { return g_dirty; }
void markDirty() { g_dirty = true; }
void clearDirty() { g_dirty = false; }

void push() {
  // One-shot log: the Bus_SPI object address tells us instantly on the next
  // board run whether the Panel's _bus pointer has been clobbered.
  static bool s_loggedBus = false;
  if (!s_loggedBus) {
    s_loggedBus = true;
    LOGI("display::push: lcd=%p bus=%p buf=%p canary=%d",
         (const void*)&g_lcd, g_lcd.busAddress(), g_buf.getBuffer(),
         (int)(canariesOk() ? 1 : 0));
  }
  busLock();
  // pushSprite() knows the sprite's own pixel format and converts it to the
  // panel's swap565 wire format. Do NOT cast getBuffer() to a pixel type and
  // pushImage() here: that would bypass the sprite-format conversion.
  g_buf.pushSprite(&g_lcd, 0, 0);
  busUnlock();
  g_dirty = false;
}
void pushIfDirty() {
  if (g_dirty) push();
}

void pushRect(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > board::LCD_W || y + h > board::LCD_H) return;
  // The rectangle's rows are not contiguous in the back buffer: send them one by one in one
  // bus transaction. As in videoPushRows(), the sprite rows already have the panel's wire
  // format when g_spriteSwap is set, so they go without conversion.
  const auto* base = static_cast<const uint8_t*>(g_buf.getBuffer());
  busLock();
  g_lcd.startWrite();
  for (int r = 0; r < h; ++r) {
    const uint8_t* row = base + ((size_t)(y + r) * board::LCD_W + (size_t)x) * 2;
    if (g_spriteSwap) g_lcd.pushImage(x, y + r, w, 1, (const lgfx::swap565_t*)row);
    else              g_lcd.pushImage(x, y + r, w, 1, (const lgfx::rgb565_t*)row);
  }
  g_lcd.endWrite();
  busUnlock();
}

void busLock() {
  if (g_busMutex) xSemaphoreTake(g_busMutex, portMAX_DELAY);
}
void busUnlock() {
  if (g_busMutex) xSemaphoreGive(g_busMutex);
}

void setBrightness(uint8_t v) {
  // Single LEDC owner: the panel's Light_PWM (ch7). Do NOT also ledcWrite here.
  g_lcd.setBrightness(v);
}

// ---- Video path -----------------------------------------------------------------
void videoBegin() { g_lcd.startWrite(); }
void videoEnd() {
  g_lcd.waitDMA();      // the sprite must not change while a band is still on the wire
  g_lcd.endWrite();
}
void videoWaitDMA() { g_lcd.waitDMA(); }

void videoClip(int x, int y, int w, int h) { g_buf.setClipRect(x, y, w, h); }
void videoUnclip() { g_buf.clearClipRect(); }

void videoDraw(int x, int y, int w, int h, const uint16_t* native, bool asSwap) {
  if (asSwap) {
    // Legacy A/B path: treat the pixels as already swapped (wrong tone for native data).
    g_buf.pushImage(x, y, w, h, native);
  } else {
    g_buf.pushImage(x, y, w, h, (const lgfx::rgb565_t*)native);
  }
}

bool spriteIsSwap() { return g_spriteSwap; }

void videoBlitSwap(int x, int y, int w, int h, const uint16_t* swapSrc, int srcStride) {
  // Does nothing unless the sprite stores swap565 (the caller checks spriteIsSwap()).
  if (!g_spriteSwap || !swapSrc) return;
  // Clip the destination to the sprite; the source origin moves with the clipped corner.
  int sx = 0, sy = 0;
  if (x < 0) { sx = -x; w += x; x = 0; }
  if (y < 0) { sy = -y; h += y; y = 0; }
  if (x + w > board::LCD_W) w = board::LCD_W - x;
  if (y + h > board::LCD_H) h = board::LCD_H - y;
  if (w <= 0 || h <= 0) return;
  auto* dst = static_cast<uint8_t*>(g_buf.getBuffer());
  const size_t rowBytes = (size_t)w * 2;
  for (int r = 0; r < h; ++r) {
    const uint16_t* src = swapSrc + (size_t)(sy + r) * (size_t)srcStride + (size_t)sx;
    std::memcpy(dst + ((size_t)(y + r) * board::LCD_W + (size_t)x) * 2, src, rowBytes);
  }
}

void videoClear(int x, int y, int w, int h, uint16_t colour) {
  g_buf.fillRect(x, y, w, h, colour);
}

void videoPushRows(int y, int rows) {
  if (rows <= 0) return;
  g_lcd.waitDMA();   // the previous band must be on the wire before the window moves
  auto* px = static_cast<uint8_t*>(g_buf.getBuffer()) + (size_t)y * board::LCD_W * 2;
  if (g_spriteSwap) {
    g_lcd.pushImageDMA(0, y, board::LCD_W, rows, (const lgfx::swap565_t*)px);
  } else {
    g_lcd.pushImageDMA(0, y, board::LCD_W, rows, (const lgfx::rgb565_t*)px);
  }
}

#if DISPLAY_SELF_TEST
void selfTest() {
  // Direct-to-panel bring-up test: no sprite, no app, just raw fillScreen().
  // If serial shows the steps but the panel stays dark, the fault is between
  // the ESP32 and the panel (wiring/backlight). If a step is missing, SPI init
  // or the bus is at fault.
  g_lcd.setBrightness(255); // maximum visibility for the test
  struct Step { uint32_t color; const char* name; };
  static const Step steps[] = {
    {TFT_RED,   "RED"},
    {TFT_GREEN, "GREEN"},
    {TFT_BLUE,  "BLUE"},
    {TFT_WHITE, "WHITE"},
  };
  for (const auto& s : steps) {
    LOGI("display: selftest %s begin t=%lu", s.name, (unsigned long)millis());
    g_lcd.fillScreen(s.color);
    delay(800);
    LOGI("display: selftest %s done  t=%lu", s.name, (unsigned long)millis());
  }
}
#endif // DISPLAY_SELF_TEST

bool canariesOk() {
  bool ok = canaryBlockOk(g_canaryBefore, 0) && canaryBlockOk(g_canaryAfter, kCanaryWords);
  // Direct check of the exact pointer implicated in the crash. At init() the
  // Panel's _bus must point at our Bus_SPI member; anything else (NULL in
  // particular) is the wild write we are hunting.
  if (g_lcd.panelBus() != g_lcd.busAddress()) ok = false;
  return ok;
}

void logCanaryCorruption() {
  LOGE("CANARY panelBus=%p expectedBus=%p lcd=%p",
       g_lcd.panelBus(), g_lcd.busAddress(), (const void*)&g_lcd);
  for (size_t i = 0; i < kCanaryWords; ++i) {
    uint32_t want = kCanaryPattern ^ (uint32_t)i;
    if (g_canaryBefore[i] != want) {
      LOGE("CANARY before[%u]: want=0x%08lx got=0x%08lx",
           (unsigned)i, (unsigned long)want, (unsigned long)g_canaryBefore[i]);
    }
  }
  for (size_t i = 0; i < kCanaryWords; ++i) {
    uint32_t want = kCanaryPattern ^ (uint32_t)(i + kCanaryWords);
    if (g_canaryAfter[i] != want) {
      LOGE("CANARY after[%u]: want=0x%08lx got=0x%08lx",
           (unsigned)i, (unsigned long)want, (unsigned long)g_canaryAfter[i]);
    }
  }
}
} // namespace display
