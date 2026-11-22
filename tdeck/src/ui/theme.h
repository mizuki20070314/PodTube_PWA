#pragma once
#include <LovyanGFX.hpp>
#include <string>
#include "core/colours.h"
#include "core/utf8.h"

namespace ui {
// ---- Text the bitmap fonts can draw (implemented in ui/text.cpp) -------------
// LovyanGFX draws a box (tofu) for every code point the font has no glyph for,
// and for every code point above U+FFFF. drawableText() removes those first, so
// call it (or theme::drawText, which calls it) for any text that is not known to
// be ASCII.

// The text as `font` can draw it: see pt::utf8::toDrawable for the rules.
//   singleLine: '\n' becomes a space (titles, labels). false keeps paragraph breaks.
//   trimEnds:   false keeps one space at each edge (text fragments measured for a caret).
std::string drawableText(const std::string& s, const lgfx::IFont* font,
                         bool singleLine = true, bool trimEnds = true);
// True when `font` has a real glyph for cp. False for every cp above U+FFFF.
bool fontHasGlyph(const lgfx::IFont* font, uint32_t cp);
// Advance width of one code point (the same value as textWidth(), cached per font).
int glyphWidth(lgfx::LGFX_Sprite& c, const lgfx::IFont* font, uint32_t cp);
} // namespace ui

namespace theme {
// All colours come from the single RGB888 -> RGB565 conversion in colours.h.
// Keep using theme::* in screens; never write a raw hex colour in a draw call.
constexpr uint16_t BG       = colours::BG;
constexpr uint16_t BG2      = colours::BG2;
constexpr uint16_t SURFACE  = colours::SURFACE;
constexpr uint16_t TEXT     = colours::TEXT;
constexpr uint16_t META     = colours::META;
constexpr uint16_t ACCENT   = colours::ACCENT;
constexpr uint16_t FOCUS    = colours::FOCUS;
constexpr uint16_t BLACK    = colours::BLACK;
constexpr uint16_t WHITE    = colours::WHITE;
constexpr uint16_t DIVIDER  = colours::DIVIDER;
constexpr uint16_t BUFFER   = colours::BUFFER;
constexpr uint16_t SUCCESS  = colours::SUCCESS;
constexpr uint16_t WARN     = colours::WARN;
constexpr uint16_t CHARGE   = colours::CHARGE;
constexpr uint16_t INACTIVE = colours::INACTIVE;
constexpr uint16_t MODAL    = colours::MODAL;
constexpr uint16_t THUMB    = colours::THUMB;
constexpr uint16_t VIDEO_BG = colours::VIDEO_BG;

// font helpers
inline void titleFont(lgfx::LGFX_Sprite& c) { c.setFont(&fonts::lgfxJapanGothicP_16); }
inline void bodyFont(lgfx::LGFX_Sprite& c) { c.setFont(&fonts::lgfxJapanGothicP_12); }
inline void metaFont(lgfx::LGFX_Sprite& c) { c.setFont(&fonts::lgfxJapanGothicP_12); }

// Shared text-draw path. Using drawString() with an explicit top_left datum
// (instead of setCursor()+print()) prevents leftover cursor/datum/padding state
// from shifting the first glyph off the left edge of a line. Font and colour
// are set immediately before the draw so a theme change cannot render invisible
// text. The text is filtered for the font first (no tofu boxes; one line).
inline void drawText(lgfx::LGFX_Sprite& c, const std::string& s,
                     int x, int y, uint16_t colour, const lgfx::IFont* font) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    c.setFont(font);
    c.setTextDatum(textdatum_t::top_left);
    c.setTextColor(colour);
    c.drawString(ui::drawableText(s, font).c_str(), x, y, font);
}

// Per-code-point width callback tied to a font; use with pt::utf8::wrap /
// pt::utf8::fitWidth so measurement and rendering use the same font. A single
// code point is answered from the glyph-width cache.
inline int charWidth(lgfx::LGFX_Sprite& c, const lgfx::IFont* font,
                     const char* s, size_t len) {
    if (len > 0) {
        size_t i = 0;
        uint32_t cp = pt::utf8::next(s, len, i);
        if (i == len) return ui::glyphWidth(c, font, cp);
    }
    c.setFont(font);
    std::string cp(s, len);
    return c.textWidth(cp.c_str());
}

// Ellipsised single line that fits maxPx. The text is filtered for the font first.
inline std::string fitText(lgfx::LGFX_Sprite& c, const lgfx::IFont* font,
                           const std::string& s, int maxPx) {
    return pt::utf8::fitWidth(ui::drawableText(s, font), maxPx,
        [&](const char* p, size_t n) { return charWidth(c, font, p, n); });
}
} // namespace theme
