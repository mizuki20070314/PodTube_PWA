#include "widgets.h"
#include "theme.h"
#include <Arduino.h>
#include <algorithm>
#include <cmath>

namespace {
// Find previous UTF-8 code point boundary before pos.
int prevCodepointBoundary(const std::string& s, int pos) {
  if (pos <= 0) return 0;
  int i = pos - 1;
  while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
  return i;
}
int nextCodepointBoundary(const std::string& s, int pos) {
  if (pos >= (int)s.size()) return (int)s.size();
  int i = pos + 1;
  while (i < (int)s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
  return i;
}

// Cursor clamped into [0, size] and moved back onto a code point boundary.
int clampedCursor(const std::string& s, int cursor) {
  if (cursor < 0) cursor = 0;
  if (cursor > (int)s.size()) cursor = (int)s.size();
  while (cursor > 0 && cursor < (int)s.size() &&
         (static_cast<unsigned char>(s[cursor]) & 0xC0) == 0x80) --cursor;
  return cursor;
}

// One run of already-filtered text, top-left aligned.
void drawRun(lgfx::LGFX_Sprite& c, const std::string& s, int x, int y, const lgfx::IFont* font) {
  if (s.empty()) return;
  c.setFont(font);
  c.setTextDatum(textdatum_t::top_left);
  c.setTextColor(theme::TEXT);
  c.drawString(s.c_str(), x, y, font);
}
}

namespace ui {

bool VerticalList::handleEvent(const InputEvent& ev) {
  if (ev.type == InputEvent::Key) {
    if (ev.key == InputEvent::K_DOWN) {
      if (focusIndex + 1 < (int)items.size()) { ++focusIndex; }
      if (focusIndex >= scrollOffset + visibleRows) scrollOffset = focusIndex - visibleRows + 1;
      if (focusIndex >= (int)items.size() - 2 && onLoadMore) onLoadMore();
      return true;
    }
    if (ev.key == InputEvent::K_UP) {
      if (focusIndex > 0) --focusIndex;
      if (focusIndex < scrollOffset) scrollOffset = focusIndex;
      return true;
    }
    if (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER) {
      if (onSelect && focusIndex >= 0 && focusIndex < (int)items.size()) onSelect(focusIndex);
      return true;
    }
  }
  return false;
}

void VerticalList::draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h) {
  c.fillRect(x, y, w, h, theme::BG);
  int rowHpx = rowH;
  int rows = h / rowHpx;
  if (rows < 1) rows = 1;
  visibleRows = rows;
  const int textX = x + 76;
  const int textW = w - 76 - 6;
  for (int i = 0; i < rows; ++i) {
    int idx = scrollOffset + i;
    if (idx >= (int)items.size()) break;
    int ry = y + i * rowHpx;
    bool focused = (idx == focusIndex);
    if (focused) c.fillRoundRect(x + 2, ry + 2, w - 4, rowHpx - 4, 6, theme::FOCUS);
    // thumbnail placeholder
    c.fillRoundRect(x + 8, ry + 6, 60, 40, 4, items[idx].thumbColor);
    // fitText cuts on code point boundaries (the old byte cut split UTF-8 sequences).
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, items[idx].title, textW),
                    textX, ry + 8, theme::TEXT, &fonts::lgfxJapanGothicP_12);
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, items[idx].meta, textW),
                    textX, ry + 28, theme::META, &fonts::lgfxJapanGothicP_12);
  }
  // load more trigger when near end
}

std::string TextField::fullText() const {
  const int cur = clampedCursor(text, cursor);
  return text.substr(0, cur) + preedit + text.substr(cur);
}

void TextField::clampCursor() { cursor = clampedCursor(text, cursor); }

void TextField::insertAtCursor(const std::string& s) {
  if (s.empty()) return;
  clampCursor();
  text.insert(cursor, s);
  cursor += (int)s.size();
}

// Commit whatever the composer still holds. A pending "n" becomes ん and a lone
// consonant is kept as typed.
void TextField::commitPreedit() {
  std::string commit;
  if (composer) {
    composer->flush(commit);
    composer->reset();
  } else {
    commit = preedit;
  }
  preedit.clear();
  insertAtCursor(commit);
}

bool TextField::handleEvent(const InputEvent& ev) {
  clampCursor();
  if (ev.type == InputEvent::Key) {
    if (ev.key == InputEvent::K_BACKSPACE) {
      if (!preedit.empty()) {
        // The composer drops its last romaji letter and keeps `preedit` in sync.
        if (!(composer && composer->backspace(preedit))) preedit.clear();
      } else if (cursor > 0) {
        int nb = prevCodepointBoundary(text, cursor);
        text.erase(nb, cursor - nb);
        cursor = nb;
      }
      return true;
    }
    if (ev.key == InputEvent::K_ENTER) {
      commitPreedit();
      cursor = (int)text.size();
      if (onSubmit) onSubmit(text);
      return true;
    }
    if (ev.key == InputEvent::K_SPACE) {
      commitPreedit();
      insertAtCursor(" ");
      return true;
    }
    if (ev.key == InputEvent::K_LEFT) {
      commitPreedit();
      if (cursor > 0) cursor = prevCodepointBoundary(text, cursor);
      return true;
    }
    if (ev.key == InputEvent::K_RIGHT) {
      commitPreedit();
      if (cursor < (int)text.size()) cursor = nextCodepointBoundary(text, cursor);
      return true;
    }
  }
  if (ev.type == InputEvent::Char) {
    if (ev.ch == ' ') {
      commitPreedit();
      insertAtCursor(" ");
      return true;
    }
    if (composer) {
      std::string commit, pre;
      if (composer->feed(ev.ch, commit, pre)) {
        insertAtCursor(commit);
        preedit = pre;
        return true;
      }
    }
    insertAtCursor(std::string(1, ev.ch));
    return true;
  }
  return false;
}

void TextField::draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h) {
  const lgfx::IFont* font = &fonts::lgfxJapanGothicP_12;
  c.fillRoundRect(x, y, w, h, 6, theme::BG2);
  c.drawRect(x, y, w, h, theme::META);
  clampCursor();
  const int padX = 6;
  const int textY = y + (h - 12) / 2;
  const int cur = clampedCursor(text, cursor);
  // Fragments are filtered without trimming, so their widths match the drawn
  // text and the caret lands right after the last glyph before it.
  const std::string before = ui::drawableText(text.substr(0, cur), font, true, false);
  const std::string pre    = ui::drawableText(preedit, font, true, false);
  const std::string after  = ui::drawableText(text.substr(cur), font, true, false);
  c.setFont(font);
  const int wBefore = c.textWidth(before.c_str());
  const int wPre    = c.textWidth(pre.c_str());
  const int caretX  = wBefore + wPre;               // caret offset from the text origin
  const int visibleW = w - 2 * padX - 2;            // room for the text and the caret
  const int scroll = caretX > visibleW ? caretX - visibleW : 0;  // keep the caret visible
  const int tx = x + padX - scroll;
  c.setClipRect(x + 2, y + 1, w - 4, h - 2);
  drawRun(c, before, tx, textY, font);
  drawRun(c, pre, tx + wBefore, textY, font);
  if (!pre.empty()) c.drawFastHLine(tx + wBefore, textY + 12, wPre, theme::TEXT);  // composing text
  drawRun(c, after, tx + caretX, textY, font);
  c.fillRect(tx + caretX, textY - 1, 2, 14, theme::TEXT);                          // caret
  c.clearClipRect();
}

void ConfirmDialog::show(App* app, const std::string& title, const std::string& body, std::function<void(bool)> cb) {
  if (!app) return;
  app->showModal(title, body);
  // callback not wired (simple); ignore cb for now
}

void ProgressBar::draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h, float frac) {
  if (frac < 0) frac = 0;
  if (frac > 1) frac = 1;
  c.fillRoundRect(x, y, w, h, 3, theme::BG2);
  c.fillRoundRect(x, y, (int)(w * frac), h, 3, theme::ACCENT);
}

void Spinner::draw(lgfx::LGFX_Sprite& c, int x, int y, int r, uint32_t phase) {
  // simple rotating arc
  float a = phase * 1.57f;
  for (int i = 0; i < 4; ++i) {
    float ang = a + i * 1.57f;
    int px = x + (int)(cosf(ang) * r);
    int py = y + (int)(sinf(ang) * r);
    c.fillCircle(px, py, 2, theme::ACCENT);
  }
}

void ToastWidget::draw(lgfx::LGFX_Sprite& c, const std::string& msg) {
  c.fillRoundRect(40, 200, 240, 24, 6, theme::DIVIDER);
  theme::drawText(c, msg, 48, 206, theme::TEXT, &fonts::lgfxJapanGothicP_12);
}

} // namespace ui
