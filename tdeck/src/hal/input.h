#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <string>

struct InputEvent {
  enum Type { None, Key, Char, Tap, Swipe } type = None;
  // Key event codes:
  enum Code : uint16_t {
    K_NONE = 0,
    K_UP, K_DOWN, K_LEFT, K_RIGHT, K_CLICK,
    K_ENTER, K_BACKSPACE, K_SPACE, K_TAB, K_ESC,
    K_SHIFT, K_SYM, K_ALT, K_MIC,
    K_VOL_UP, K_VOL_DOWN
  };
  uint16_t key = K_NONE;
  char ch = 0;
  int x = 0, y = 0;
  int dx = 0, dy = 0;
  bool pressed = true;
  // modifier state flags
  bool shift = false;
  bool sym = false;
  bool alt = false;
  bool mic = false;
};

namespace input {
void init();
// Drain one event from the queue (non-blocking). Returns false if empty.
bool getEvent(InputEvent& ev);
// Inject an event (used by serial debug KEY command).
void inject(const InputEvent& ev);
QueueHandle_t queue();

// Touch transform configuration.
void setTouchTransform(bool swapXY, bool invertX, bool invertY);
// Poll keyboard+touch. Call from App::tick().
void tick();

// Keyboard backlight (0..255) via MCU command 0x01.
void setKeyboardBacklight(uint8_t v);
}