#pragma once
#include <LovyanGFX.hpp>
#include <cstdint>
#include <initializer_list>
#include <string>
#include "core/colours.h"

namespace ui {

constexpr int kFooterRuleY = 223;     // DIVIDER rule above the hint band
constexpr int kFooterTextY = 226;     // 12 px text, centred in the band y 224..239
constexpr int kFooterTextMaxW = 308;  // text from x 6 to x 314; the busy spinner is above the band (y 200..219)

// One key hint. The key is written as it is on the key ("Enter", "Back", "M", "↑↓"): a literal
// string, not translated. The label is what it does, from i18n. An empty key draws the label
// as plain text; an empty label draws the key alone (English "Back").
struct KeyHint {
    const char* key;
    const char* label;
};

// Draws the hints in one row, with the text top at y: each key in keyColour, then its label in
// labelColour, 4 px between key and label and 12 px between items. When they do not fit, the
// gaps shrink to 6 px; then the last label is cut with "..." (or dropped, if not even that fits).
// x and w give the row. Only text is drawn, so the caller clears the background first.
// Allocates nothing and reads only the font and the string data, so the player HUD can call it
// from the video task.
void drawKeyHints(lgfx::LGFX_Sprite& c, int y, std::initializer_list<KeyHint> items,
                  int x = 6, int w = kFooterTextMaxW,
                  uint16_t keyColour = colours::TEXT, uint16_t labelColour = colours::META);

// The hint line at the bottom of a screen: a rule at y 223, the band y 224..239 cleared, then the
// hints at kFooterTextY. Screen content must end above y 223 (use h = kFooterRuleY - top).
void drawFooterHint(lgfx::LGFX_Sprite& c, std::initializer_list<KeyHint> items);

// The old flat-string form (one string with keys and labels mixed). Only the watch, video menu
// and settings screens still use it; remove it when they move to the items form.
void drawFooterHint(lgfx::LGFX_Sprite& c, const char* text);

} // namespace ui
