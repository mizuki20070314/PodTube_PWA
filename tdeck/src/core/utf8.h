#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pt { namespace utf8 {

// Decode one code point from s[i], advancing i. Invalid bytes become U+FFFD and
// consume one byte. Returns 0 when i >= n (end of input).
uint32_t next(const char* s, size_t n, size_t& i);

// Number of code points in s.
size_t length(const std::string& s);

// Byte offset of the cpIndex-th code point (0-based). Returns s.size() if
// cpIndex is past the end.
size_t byteOffset(const std::string& s, size_t cpIndex);

// Remove the last code point (if any).
void deleteLast(std::string& s);

// Strip control characters (except '\n'); optionally collapse runs of whitespace
// (spaces/tabs/CR) to a single space.
std::string sanitize(const std::string& s, bool collapseWhitespace = false);

// UTF-8 bytes of one code point. Values that are not Unicode scalar values
// (above U+10FFFF, surrogates) encode as U+FFFD.
std::string encode(uint32_t cp);

// Per-code-point width callback: given the UTF-8 bytes of one code point and
// their byte length, return its width in pixels.
using WidthFn = std::function<int(const char* utf8, size_t len)>;

// Return s if it fits in maxPx, otherwise the longest prefix that fits plus
// "..." (the ellipsis width is accounted for).
std::string fitWidth(const std::string& s, int maxPx, const WidthFn& widthFn);

// Break s into at most maxLines lines, each no wider than maxPx. CJK code
// points may break anywhere; Latin text breaks at spaces (hard-break for long
// words). If the text does not fit, the last line is suffixed with "...".
std::vector<std::string> wrap(const std::string& s, int maxPx, int maxLines,
                              const WidthFn& widthFn);

// ---- Text a bitmap font can draw ------------------------------------------
// LovyanGFX draws a box for every code point the font has no glyph for, and for
// every code point above U+FFFF. These helpers remove such code points before
// drawing. The font check itself is injected (ui::drawableText supplies it from
// the font's glyph table); everything here is host-testable.

// Predicate: true when the font draws the code point with a real glyph.
using GlyphFn = std::function<bool(uint32_t cp)>;

// Code points removed without asking the font: controls, zero-width and bidi
// format characters, variation selectors, combining marks, private use,
// noncharacters, U+FFFD, scripts the Japanese fonts never carry (Hebrew through
// Lao), and every code point above U+FFFF (emoji and pictographs).
bool isDroppable(uint32_t cp);

// Unicode space characters (NBSP, ideographic space, en/em spaces, ...). They
// are written as a single ' '.
bool isSpaceVariant(uint32_t cp);

// A look-alike for a code point the font lacks: fullwidth ASCII (U+FF01..U+FF5E),
// curly quotes, dashes. Returns 0 when there is none.
uint32_t fallbackCodePoint(uint32_t cp);

// The text to draw with a font:
//  - drops droppable code points and those hasGlyph() rejects (fallbackCodePoint
//    is tried first), so hasGlyph is never asked about a code point above U+FFFF;
//  - maps tabs, CR and Unicode spaces to ' ' and collapses runs of spaces to one;
//  - singleLine: '\n' becomes a space; otherwise '\n' is kept as a hard break;
//  - trimEnds: drop leading and trailing spaces. false keeps one space at each
//    edge where the input had whitespace (used to measure a caret position).
//    With trimEnds, a bracket pair that the filter emptied goes too: "A (강남) B" ->
//    "A B" (also （）, [], 【】, 「」). A pair that was already empty in the input stays.
// The result is valid UTF-8 and toDrawable(toDrawable(s)) == toDrawable(s).
std::string toDrawable(const std::string& s, const GlyphFn& hasGlyph,
                       bool singleLine = true, bool trimEnds = true);

}} // namespace pt::utf8
