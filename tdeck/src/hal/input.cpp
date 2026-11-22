#include "hal/input.h"
#include "hal/board.h"
#include "core/log.h"
#include <Arduino.h>
#include <Wire.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace {
QueueHandle_t g_queue = nullptr;
SemaphoreHandle_t g_i2cMutex = nullptr;

// Trackball debounce
volatile uint32_t g_tb_last[5] = {0,0,0,0,0};
const uint32_t TB_DEBOUNCE_US = 2000;

void pushEvent(const InputEvent& ev) {
  if (!g_queue) return;
  InputEvent copy = ev;
  xQueueSend(g_queue, &copy, 0);
}
void pushEventFromISR(const InputEvent& ev) {
  if (!g_queue) return;
  InputEvent copy = ev;
  BaseType_t hpw = pdFALSE;
  xQueueSendFromISR(g_queue, &copy, &hpw);
  if (hpw) portYIELD_FROM_ISR();
}

void isrUp() {
  uint32_t now = micros();
  if (now - g_tb_last[0] < TB_DEBOUNCE_US) return;
  g_tb_last[0] = now;
  InputEvent e; e.type=InputEvent::Key; e.key=InputEvent::K_UP; e.pressed=true;
  pushEventFromISR(e);
}
void isrDown() {
  uint32_t now = micros();
  if (now - g_tb_last[1] < TB_DEBOUNCE_US) return;
  g_tb_last[1] = now;
  InputEvent e; e.type=InputEvent::Key; e.key=InputEvent::K_DOWN; e.pressed=true;
  pushEventFromISR(e);
}
void isrLeft() {
  uint32_t now = micros();
  if (now - g_tb_last[2] < TB_DEBOUNCE_US) return;
  g_tb_last[2] = now;
  InputEvent e; e.type=InputEvent::Key; e.key=InputEvent::K_LEFT; e.pressed=true;
  pushEventFromISR(e);
}
void isrRight() {
  uint32_t now = micros();
  if (now - g_tb_last[3] < TB_DEBOUNCE_US) return;
  g_tb_last[3] = now;
  InputEvent e; e.type=InputEvent::Key; e.key=InputEvent::K_RIGHT; e.pressed=true;
  pushEventFromISR(e);
}
void isrClick() {
  uint32_t now = micros();
  if (now - g_tb_last[4] < TB_DEBOUNCE_US) return;
  g_tb_last[4] = now;
  InputEvent e; e.type=InputEvent::Key; e.key=InputEvent::K_CLICK; e.pressed=true;
  pushEventFromISR(e);
}

bool i2cWriteByte(uint8_t addr, uint8_t b) {
  Wire.beginTransmission(addr);
  Wire.write(b);
  return Wire.endTransmission() == 0;
}
int i2cRead(uint8_t addr, uint8_t* buf, size_t n) {
  Wire.requestFrom(addr, (uint8_t)n);
  size_t got = 0;
  while (Wire.available() && got < n) buf[got++] = Wire.read();
  return (int)got;
}

// Keyboard state (raw mode)
bool g_raw_matrix = false;
bool g_ctrl_reported = false;   // Mic drives Ctrl
bool g_mic_held = false;
bool g_sym_held = false;
bool g_sym_alone = false;
bool g_sym_tap_pending = false;
uint8_t g_kb_backlight = 127;

// Touch transform
bool g_swap = true;
bool g_invX = true;
bool g_invY = false;
bool g_touch_down = false;
int g_touch_x = 0, g_touch_y = 0;

void emitChar(char c, bool shift, bool sym, bool mic) {
  InputEvent e;
  e.shift = shift; e.sym = sym; e.alt = false; e.mic = mic;
  if (c == '\r' || c == '\n') { e.type=InputEvent::Key; e.key=InputEvent::K_ENTER; pushEvent(e); return; }
  if (c == '\b' || c == 0x7f) { e.type=InputEvent::Key; e.key=InputEvent::K_BACKSPACE; pushEvent(e); return; }
  if (c == '\t') { e.type=InputEvent::Key; e.key=InputEvent::K_TAB; pushEvent(e); return; }
  if (c == 0x1b) { e.type=InputEvent::Key; e.key=InputEvent::K_ESC; pushEvent(e); return; }
  if (c == ' ') { e.type=InputEvent::Key; e.key=InputEvent::K_SPACE; pushEvent(e); return; }
  // Ctrl+A..Z arrive as ASCII 1..26
  if (c >= 1 && c <= 26) {
    char letter = (char)('a' + (c - 1));
    InputEvent ce; ce.type = InputEvent::Char; ce.ch = letter;
    ce.shift = false; ce.sym = sym; ce.alt = false; ce.mic = true; // ctrl
    pushEvent(ce);
    return;
  }
  InputEvent ce; ce.type = InputEvent::Char; ce.ch = c;
  ce.shift = shift; ce.sym = sym; ce.alt = false; ce.mic = mic;
  pushEvent(ce);
}

// Port of tdeck_keyboard_update_modifiers
void updateModifiers(const uint8_t* matrix, bool have_char) {
  bool mic_held = (matrix[0] >> 6) & 1;
  bool sym_held = (matrix[0] >> 2) & 1;
  bool other_key = false;
  for (int col = 0; col < 5; ++col) {
    uint8_t mask = matrix[col];
    if (col == 0) mask &= ~(1 << 2); // exclude SYM
    if (mask) other_key = true;
  }
  bool want_ctrl = mic_held && !sym_held;
  if (want_ctrl != g_ctrl_reported) {
    g_ctrl_reported = want_ctrl;
    InputEvent e; e.type = InputEvent::Key; e.key = InputEvent::K_MIC; e.pressed = want_ctrl;
    e.sym = sym_held; e.mic = want_ctrl;
    pushEvent(e);
  }
  g_mic_held = mic_held;

  if (sym_held) {
    if (!g_sym_held) {
      g_sym_held = true;
      g_sym_alone = !have_char;
    }
    if (other_key || have_char) g_sym_alone = false;
  } else if (g_sym_held) {
    g_sym_held = false;
    if (g_sym_alone && !have_char) g_sym_tap_pending = true;
  }
}

void pollKeyboard() {
  if (xSemaphoreTake(g_i2cMutex, pdMS_TO_TICKS(5)) != pdTRUE) return;
  if (g_raw_matrix) {
    // KEY mode: read char
    i2cWriteByte(board::KBD_ADDR, 0x04);
    uint8_t val = 0;
    int r = i2cRead(board::KBD_ADDR, &val, 1);
    bool have_char = (r == (int)sizeof(val) && val != 0);

    // RAW mode: read matrix
    i2cWriteByte(board::KBD_ADDR, 0x03);
    uint8_t matrix[5] = {0};
    int mr = i2cRead(board::KBD_ADDR, matrix, 5);
    if (mr == (int)sizeof(matrix)) {
      updateModifiers(matrix, have_char);
    }

    // back to KEY mode
    i2cWriteByte(board::KBD_ADDR, 0x04);

    // Sym tap -> Tab, one poll after release, only if no char
    if (g_sym_tap_pending) {
      g_sym_tap_pending = false;
      if (!have_char) {
        InputEvent e; e.type = InputEvent::Key; e.key = InputEvent::K_TAB;
        e.sym = g_sym_held; e.mic = g_ctrl_reported;
        pushEvent(e);
      }
    }

    // Report character
    if (have_char && val) {
      if (g_ctrl_reported) g_sym_alone = false; // not alone if char
      if (g_sym_held) g_sym_alone = false;
      bool shift = (val >= 'A' && val <= 'Z');
      emitChar((char)val, shift, g_sym_held, g_ctrl_reported);
    }
  } else {
    // Fallback: plain ASCII
    uint8_t val = 0;
    int r = i2cRead(board::KBD_ADDR, &val, 1);
    if (r == 1 && val != 0) {
      bool shift = (val >= 'A' && val <= 'Z');
      emitChar((char)val, shift, false, false);
    }
  }
  xSemaphoreGive(g_i2cMutex);
}

void pollTouch() {
  if (xSemaphoreTake(g_i2cMutex, pdMS_TO_TICKS(5)) != pdTRUE) return;
  uint8_t status = 0;
  Wire.beginTransmission(board::TOUCH_ADDR);
  Wire.write(0x81); Wire.write(0x4E);
  if (Wire.endTransmission(false) != 0) { xSemaphoreGive(g_i2cMutex); return; }
  if (i2cRead(board::TOUCH_ADDR, &status, 1) != 1) { xSemaphoreGive(g_i2cMutex); return; }
  uint8_t npoints = status & 0x0F;
  bool ready = (status & 0x80) != 0;
  if (!ready || npoints == 0) {
    Wire.beginTransmission(board::TOUCH_ADDR);
    Wire.write(0x81); Wire.write(0x4E); Wire.write(0x00);
    Wire.endTransmission();
    g_touch_down = false;
    xSemaphoreGive(g_i2cMutex);
    return;
  }
  Wire.beginTransmission(board::TOUCH_ADDR);
  Wire.write(0x81); Wire.write(0x50);
  Wire.endTransmission(false);
  uint8_t pt[8] = {0};
  if (i2cRead(board::TOUCH_ADDR, pt, 8) != 8) { xSemaphoreGive(g_i2cMutex); return; }
  int rx = pt[0] | (pt[1] << 8);
  int ry = pt[2] | (pt[3] << 8);
  int x = rx, y = ry;
  if (g_swap) { int t = x; x = y; y = t; }
  if (g_invX) x = (g_swap ? 320 : 240) - 1 - x;
  if (g_invY) y = (g_swap ? 240 : 320) - 1 - y;
  if (x < 0) x = 0;
  if (x >= board::LCD_W) x = board::LCD_W - 1;
  if (y < 0) y = 0;
  if (y >= board::LCD_H) y = board::LCD_H - 1;
  Wire.beginTransmission(board::TOUCH_ADDR);
  Wire.write(0x81); Wire.write(0x4E); Wire.write(0x00);
  Wire.endTransmission();
  if (!g_touch_down) {
    g_touch_down = true;
    g_touch_x = x; g_touch_y = y;
    InputEvent e; e.type = InputEvent::Tap; e.x = x; e.y = y;
    pushEvent(e);
  } else {
    int dy = y - g_touch_y;
    if (abs(dy) > 40) {
      InputEvent e; e.type = InputEvent::Swipe; e.x = x; e.y = y; e.dy = dy;
      pushEvent(e);
      g_touch_y = y;
    }
  }
  xSemaphoreGive(g_i2cMutex);
}

void inputTask(void* arg) {
  for (;;) {
    pollKeyboard();
    pollTouch();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
} // namespace

namespace input {
void init() {
  // Every producer/consumer (ISR, poll, inject, serial KEY) uses this exact
  // InputEvent type and xQueueCreate's item size is sizeof(InputEvent), so the
  // queue storage cannot be overrun by a differently-sized sender. Log the size
  // once so the board run can confirm it.
  static_assert(sizeof(InputEvent) <= 64, "InputEvent unexpectedly large for the 64-slot input queue");
  g_queue = xQueueCreate(64, sizeof(InputEvent));
  LOGI("input: queue item size=%u bytes", (unsigned)sizeof(InputEvent));
  g_i2cMutex = xSemaphoreCreateMutex();
  Wire.begin(board::I2C_SDA, board::I2C_SCL, 400000);

  pinMode(board::TB_UP, INPUT_PULLUP);
  pinMode(board::TB_DOWN, INPUT_PULLUP);
  pinMode(board::TB_LEFT, INPUT_PULLUP);
  pinMode(board::TB_RIGHT, INPUT_PULLUP);
  pinMode(board::TB_CLICK, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(board::TB_UP), isrUp, FALLING);
  attachInterrupt(digitalPinToInterrupt(board::TB_DOWN), isrDown, FALLING);
  attachInterrupt(digitalPinToInterrupt(board::TB_LEFT), isrLeft, FALLING);
  attachInterrupt(digitalPinToInterrupt(board::TB_RIGHT), isrRight, FALLING);
  attachInterrupt(digitalPinToInterrupt(board::TB_CLICK), isrClick, FALLING);

  // Probe raw matrix once.
  if (xSemaphoreTake(g_i2cMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    i2cWriteByte(board::KBD_ADDR, 0x03);
    uint8_t scratch[5] = {0};
    int r = i2cRead(board::KBD_ADDR, scratch, 5);
    g_raw_matrix = (r == 5);
    i2cWriteByte(board::KBD_ADDR, 0x04);
    xSemaphoreGive(g_i2cMutex);
  }

  xTaskCreate(inputTask, "input", 4096, nullptr, 2, nullptr);
}

bool getEvent(InputEvent& ev) {
  if (!g_queue) return false;
  return xQueueReceive(g_queue, &ev, 0) == pdTRUE;
}

void inject(const InputEvent& ev) {
  pushEvent(ev);
}

QueueHandle_t queue() { return g_queue; }

void setTouchTransform(bool swapXY, bool invertX, bool invertY) {
  g_swap = swapXY; g_invX = invertX; g_invY = invertY;
}

void tick() {}

void setKeyboardBacklight(uint8_t v) {
  if (xSemaphoreTake(g_i2cMutex, pdMS_TO_TICKS(5)) != pdTRUE) return;
  g_kb_backlight = v;
  Wire.beginTransmission(board::KBD_ADDR);
  Wire.write(0x01); Wire.write(v);
  Wire.endTransmission();
  xSemaphoreGive(g_i2cMutex);
}
} // namespace input