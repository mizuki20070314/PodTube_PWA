// Font-aware text helpers: glyph presence and advance caches, drawableText().
#include "ui/theme.h"
#include "core/utf8.h"

#include <cstdint>

namespace ui {

namespace {
struct GlyphSlot {
    const void* font = nullptr;
    uint32_t cp = 0;
    int16_t width = -1;   // advance in px, -1 = not measured yet
    uint8_t has = 0;      // 0 = not asked yet, 1 = glyph present, 2 = absent
};

// Direct-mapped cache keyed by (font, code point). A miss costs one lookup in
// the font's glyph table (flash), which adds up when every visible row is
// filtered and measured on every frame. UI thread only.
constexpr uint32_t kSlots = 512;
GlyphSlot s_slots[kSlots];

GlyphSlot& slotFor(const lgfx::IFont* font, uint32_t cp) {
    const uint32_t h = (cp * 2654435761u) ^ ((uint32_t)(uintptr_t)font * 2246822519u);
    GlyphSlot& s = s_slots[h >> 23];   // top 9 bits: 0..511
    if (s.font != font || s.cp != cp) {
        s.font = font;
        s.cp = cp;
        s.width = -1;
        s.has = 0;
    }
    return s;
}
} // namespace

bool fontHasGlyph(const lgfx::IFont* font, uint32_t cp) {
    if (!font) return true;          // nothing to check against
    if (cp > 0xFFFF) return false;   // bitmap fonts are indexed by 16-bit code point
    GlyphSlot& s = slotFor(font, cp);
    if (s.has == 0) {
        // updateFontMetric() returns false exactly when LovyanGFX would draw the
        // tofu box for this code point.
        lgfx::FontMetrics fm{};
        s.has = font->updateFontMetric(&fm, (uint16_t)cp) ? 1 : 2;
    }
    return s.has == 1;
}

int glyphWidth(lgfx::LGFX_Sprite& c, const lgfx::IFont* font, uint32_t cp) {
    if (cp > 0xFFFF || !font) {
        c.setFont(font);
        return c.textWidth(pt::utf8::encode(cp).c_str());
    }
    GlyphSlot& s = slotFor(font, cp);
    if (s.width < 0) {
        c.setFont(font);
        s.width = (int16_t)c.textWidth(pt::utf8::encode(cp).c_str());
    }
    return s.width;
}

std::string drawableText(const std::string& s, const lgfx::IFont* font,
                         bool singleLine, bool trimEnds) {
    return pt::utf8::toDrawable(
        s, [font](uint32_t cp) { return fontHasGlyph(font, cp); }, singleLine, trimEnds);
}

} // namespace ui
