#include "ui/avatar.h"
#include "ui/theme.h"
#include "core/colours.h"
#include "core/utf8.h"

#include <cmath>
#include <cstdint>

namespace ui {

namespace {

// Muted discs for letter avatars. The disc is picked from the name, so one channel
// keeps its colour between visits.
constexpr uint16_t kDiscs[] = {
    colours::rgb565(0x3d, 0x5a, 0x80), colours::rgb565(0x6b, 0x4c, 0x7a),
    colours::rgb565(0x2a, 0x6f, 0x5e), colours::rgb565(0x8a, 0x4b, 0x3a),
    colours::rgb565(0x4a, 0x6b, 0x2f), colours::rgb565(0x5a, 0x5a, 0x8a),
};

// Paints the parts of the d x d square that lie outside the circle with bg.
void maskCorners(lgfx::LGFX_Sprite& c, int x, int y, int d, uint16_t bg) {
    const float r = d / 2.0f;
    for (int dy = 0; dy < d; ++dy) {
        const float yc = dy + 0.5f - r;
        const float half2 = r * r - yc * yc;
        const float half = half2 > 0.0f ? std::sqrt(half2) : 0.0f;
        const int inset = static_cast<int>(std::ceil(r - half));
        if (inset <= 0) continue;
        c.fillRect(x, y + dy, inset, 1, bg);
        c.fillRect(x + d - inset, y + dy, inset, 1, bg);
    }
}

void drawLetterDisc(lgfx::LGFX_Sprite& c, int x, int y, int d, const std::string& name) {
    const lgfx::IFont* f = &fonts::lgfxJapanGothicP_16;
    uint32_t h = 2166136261u;  // FNV-1a over the name
    for (unsigned char ch : name) {
        h ^= ch;
        h *= 16777619u;
    }
    const uint16_t disc = kDiscs[h % (sizeof(kDiscs) / sizeof(kDiscs[0]))];

    const int r = d / 2;
    c.fillCircle(x + r, y + r, r - 1, disc);

    const std::string shown = ui::drawableText(name, f);
    if (shown.empty()) return;
    size_t i = 0;
    uint32_t cp = pt::utf8::next(shown.c_str(), shown.size(), i);
    if (cp >= 'a' && cp <= 'z') cp -= 32;  // upper-case the ASCII initial
    const std::string letter = pt::utf8::encode(cp);
    c.setFont(f);
    const int tw = c.textWidth(letter.c_str());
    theme::drawText(c, letter, x + (d - tw) / 2, y + (d - 16) / 2, theme::WHITE, f);
}

} // namespace

void drawAvatar(lgfx::LGFX_Sprite& c, int x, int y, int d,
                const uint16_t* px, int pw, int ph, const std::string& name, uint16_t bg) {
    if (d <= 0) return;
    if (px && pw == d && ph == d) {
        c.pushImage(x, y, d, d, reinterpret_cast<const lgfx::rgb565_t*>(px));
        maskCorners(c, x, y, d, bg);
        return;
    }
    drawLetterDisc(c, x, y, d, name);
}

} // namespace ui
