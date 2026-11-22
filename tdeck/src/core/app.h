#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <memory>
#include <vector>
#include <string>
#include <functional>
#include <mutex>
#include "hal/input.h"
#include "ui/spinner.h"

class App;
class Screen {
public:
  virtual ~Screen() = default;
  App* app = nullptr;
  // Called once, when the screen is pushed or replaces another screen. Never
  // called again for the same instance (see onResume).
  virtual void onEnter() {}
  // Called when the screen is popped or replaced. Cancel every API request
  // and callback registration here: the object is destroyed right after.
  virtual void onLeave() {}
  // Another screen was pushed above this one.
  virtual void onPause() {}
  // The screen above this one was popped. Redraw only; do not reload.
  virtual void onResume() {}
  virtual void onEvent(const InputEvent&) {}
  virtual void tick() {}
  virtual void draw(lgfx::LGFX_Sprite& canvas, bool full) {}
  // Used by STATE and the push/pop INFO logs. Overridden by every screen.
  virtual const char* name() const { return "Screen"; }
};

class App {
public:
  App();
  void init();
  void tick();

  // push/replace call onEnter() of the new screen; pop/replace call onLeave()
  // of the old one. A popped or replaced screen is destroyed at the end of the
  // current tick(), so a screen may pop or replace itself from its own
  // onEvent()/tick() and then return.
  void push(std::unique_ptr<Screen> s);
  void pop();
  void replace(std::unique_ptr<Screen> s);
  Screen* top() const;
  size_t stackSize() const;
  const char* screenName() const;

  // Thread-safe callback queue drained at the start of tick().
  void post(std::function<void()> cb);

  // Exclusive display mode for the video player: while on, App does not push
  // the back buffer to the LCD. Player draws directly. Overlays (HUD) can be
  // drawn on demand via drawOverlayNow().
  void setExclusiveDisplay(bool on);
  bool exclusiveDisplay() const;
  void drawOverlayNow();

  // Status bar / now playing.
  void setNowPlaying(const std::string& t);
  const std::string& nowPlaying() const;

  // Toasts.
  void toast(const std::string& msg, uint32_t ms = 2000);
  // Modal dialog. Enter, Click, Backspace or ESC closes it; while it is open
  // it takes all key input.
  void showModal(const std::string& title, const std::string& body);
  void closeModal();
  bool modalOpen() const;
  // Busy spinner.
  void setBusy(bool b);
  bool busy() const;

  void markDirty();
  bool dirty() const;

  // Back buffer access for screens.
  lgfx::LGFX_Sprite& canvas();
private:
  void drawFrame();
  void drawStatusBar(lgfx::LGFX_Sprite& c);
  void drawToast(lgfx::LGFX_Sprite& c);
  void drawModal(lgfx::LGFX_Sprite& c);
  // Busy spinner: drawn by drawFrame(), turned between frames by tickSpinner() (see app.cpp).
  void drawBusy(lgfx::LGFX_Sprite& c);
  void drawSpinnerDots(lgfx::LGFX_Sprite& c);
  void tickSpinner();

  std::vector<std::unique_ptr<Screen>> stack_;
  // Screens popped or replaced during the current tick. Destroyed at its end.
  std::vector<std::unique_ptr<Screen>> dying_;
  std::vector<std::function<void()>> postQueue_;
  // mutex for postQueue_
  // (simple: disable interrupts? use FreeRTOS mutex)
  void* postMutex_ = nullptr;

  std::string now_playing_;
  std::string toast_msg_;
  uint32_t toast_until_ = 0;
  bool modal_ = false;
  std::string modal_title_, modal_body_;
  bool busy_ = false;
  // Busy spinner state. spinBg_ is the screen under the spinner's square (raw sprite pixels),
  // saved by the last full frame that drew the spinner; spinSaved_ says it is valid.
  uint16_t spinBg_[ui::spinner::kSize * ui::spinner::kSize] = {};
  bool spinSaved_ = false;
  int spinHead_ = 0;          // the dot at the head of the ring
  uint32_t spinLastMs_ = 0;   // when the ring last turned
  bool dirty_ = true;
  bool exclusive_ = false;
  int lastMinute_ = -1;
  // drawFrame instrumentation (throttled INFO log every 5 s).
  uint32_t drawCount_ = 0;
  uint32_t skipCount_ = 0;
  uint32_t lastDrawLog_ = 0;
  uint32_t lastDraw_ = 0;
};
extern App* g_app;
