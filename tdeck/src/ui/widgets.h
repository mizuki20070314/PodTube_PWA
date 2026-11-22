#pragma once
#include <LovyanGFX.hpp>
#include <Arduino.h>
#include <functional>
#include <string>
#include <vector>
#include "core/app.h"
#include "core/colours.h"
#include "hal/input.h"
#include "kana.h"

namespace ui {

// Vertical scrolling list with focus and "load more".
class VerticalList {
public:
  struct Item { std::string title; std::string meta; uint16_t thumbColor = colours::THUMB; };
  std::vector<Item> items;
  int focusIndex = 0;
  int scrollOffset = 0;
  int visibleRows = 4;
  int rowH = 56;
  std::function<void(int)> onSelect;
  std::function<void()> onLoadMore;

  void clear() { items.clear(); focusIndex = 0; scrollOffset = 0; }
  void append(const std::vector<Item>& more) {
    for (auto& it : more) items.push_back(it);
  }
  bool handleEvent(const InputEvent& ev);
  void draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h);
};

// Text field with a caret placed by measured width, UTF-8 backspace and an
// optional kana composer. `preedit` is the text being composed: it is drawn
// underlined at the caret and committed by Enter, Space, Left/Right and submit.
class TextField {
public:
  std::string text;       // committed text
  std::string preedit;    // in-progress (kana being composed)
  int cursor = 0;         // byte offset into text (on a code point boundary)
  Composer* composer = nullptr;
  bool focused = true;
  std::function<void(const std::string&)> onSubmit;

  bool handleEvent(const InputEvent& ev);
  void draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h);
  // The text as shown: text before the caret, then preedit, then the rest.
  std::string fullText() const;

private:
  void clampCursor();
  void insertAtCursor(const std::string& s);
  void commitPreedit();
};

// Confirm dialog helper (modal via App).
struct ConfirmDialog {
  static void show(App* app, const std::string& title, const std::string& body,
                   std::function<void(bool)> cb);
};

// Progress bar.
struct ProgressBar {
  static void draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h, float frac);
};

// Spinner.
struct Spinner {
  static void draw(lgfx::LGFX_Sprite& c, int x, int y, int r, uint32_t phase);
};

// Toast widget (app-level already); helper to draw.
struct ToastWidget {
  static void draw(lgfx::LGFX_Sprite& c, const std::string& msg);
};

} // namespace ui
