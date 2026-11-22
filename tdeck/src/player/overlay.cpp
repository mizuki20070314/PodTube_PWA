#include "player/overlay.h"
#ifdef ARDUINO
#include "hal/display.h"
#include "core/utf8.h"
#include "ui/theme.h"
#include <algorithm>
#include <cstdint>

namespace player { namespace overlay {

namespace {

constexpr int kCapBottom = 207;    // the caption's last row (the picture ends at row 209)
constexpr int kCapLineH = 18;      // 16 px font
constexpr int kCapTextW = 288;     // text width per line; the box adds 6 px on each side
constexpr int kCapPadX = 6;
constexpr int kCapPadY = 3;
constexpr int kCapMaxW = kCapTextW + 2 * kCapPadX;

const lgfx::IFont* f16() { return &fonts::lgfxJapanGothicP_16; }
const lgfx::IFont* f12() { return &fonts::lgfxJapanGothicP_12; }

// Glyph check straight from the font (no cache, see the header).
bool hasGlyph(const lgfx::IFont* font, uint32_t cp) {
    if (!font) return true;
    if (cp > 0xFFFF) return false;   // bitmap fonts are indexed by a 16-bit code point
    lgfx::FontMetrics fm{};
    return font->updateFontMetric(&fm, (uint16_t)cp);
}

std::string drawable(const std::string& s, const lgfx::IFont* font, bool singleLine) {
    return pt::utf8::toDrawable(s, [font](uint32_t cp) { return hasGlyph(font, cp); }, singleLine, true);
}

// Advance of one code point (the code point's own bytes are measured, so no cache is needed).
int cpWidth(lgfx::LGFX_Sprite& c, const lgfx::IFont* font, const char* p, size_t n) {
    c.setFont(font);
    return c.textWidth(std::string(p, n).c_str());
}

int lineWidth(lgfx::LGFX_Sprite& c, const lgfx::IFont* font, const std::string& s) {
    c.setFont(font);
    return c.textWidth(s.c_str());
}

void putText(lgfx::LGFX_Sprite& c, const lgfx::IFont* font, const std::string& s, int x, int y, uint16_t colour) {
    c.setFont(font);
    c.setTextDatum(textdatum_t::top_left);
    c.setTextColor(colour);
    c.drawString(s.c_str(), x, y, font);
}

} // namespace

std::unique_ptr<lgfx::LGFX_Sprite> makeLayer(int w, int h) {
    if (w <= 0 || h <= 0) return nullptr;
    auto s = std::make_unique<lgfx::LGFX_Sprite>(&display::device());
    s->setColorDepth(16);
    s->setPsram(true);
    if (!s->createSprite(w, h) || !s->getBuffer()) return nullptr;
    s->fillScreen(theme::BLACK);
    return s;
}

std::unique_ptr<lgfx::LGFX_Sprite> renderCaption(const std::string& text, int& x, int& y, int& w, int& h) {
    x = y = w = h = 0;
    const std::string src = drawable(text, f16(), true);
    if (src.empty()) return nullptr;
    // A small scratch sprite carries the font for the measurement; the layer is sized afterwards.
    auto scratch = makeLayer(8, 8);
    if (!scratch) return nullptr;
    auto wfn = [&scratch](const char* p, size_t n) { return cpWidth(*scratch, f16(), p, n); };
    const std::vector<std::string> lines = pt::utf8::wrap(src, kCapTextW, 2, wfn);
    if (lines.empty()) return nullptr;
    std::vector<int> widths;
    int widest = 0;
    for (const auto& l : lines) {
        widths.push_back(lineWidth(*scratch, f16(), l));
        widest = std::max(widest, widths.back());
    }
    const int boxW = std::min(kCapMaxW, widest + 2 * kCapPadX);
    const int boxH = (int)lines.size() * kCapLineH + 2 * kCapPadY;
    auto layer = makeLayer(boxW, boxH);   // black: the solid box behind the text
    if (!layer) return nullptr;
    for (size_t i = 0; i < lines.size(); ++i) {
        const int lx = (boxW - widths[i]) / 2;
        putText(*layer, f16(), lines[i], lx, kCapPadY + (int)i * kCapLineH, theme::WHITE);
    }
    w = boxW;
    h = boxH;
    x = (board::LCD_W - boxW) / 2;
    y = kCapBottom + 1 - boxH;
    return layer;
}

std::unique_ptr<lgfx::LGFX_Sprite> renderFlashIcon(stateicon::Kind kind, int& x, int& y, int& w, int& h) {
    x = y = w = h = 0;
    const int d = 2 * stateicon::kLargeR + 2;
    auto layer = makeLayer(d, d);   // black: transparent, because the layer is keyed
    if (!layer) return nullptr;
    stateicon::drawLarge(*layer, kind, d / 2, d / 2, theme::BG2, theme::WHITE);
    w = d;
    h = d;
    x = (board::LCD_W - d) / 2;
    y = display::kVideoY + (display::kVideoH - d) / 2;
    return layer;
}

int menuHeight(int rows) {
    return 8 + rows * kMenuRowH + 4;
}

void menuPlacement(int rows, int& x, int& y, int& w, int& h) {
    w = kMenuW;
    h = menuHeight(rows);
    x = (board::LCD_W - w) / 2;
    y = display::kVideoY + (display::kVideoH - h) / 2;
}

void drawMenu(lgfx::LGFX_Sprite& c, int ox, int oy, const std::vector<std::string>& labels, int focus) {
    const int n = (int)labels.size();
    const int h = menuHeight(n);
    c.fillRoundRect(ox, oy, kMenuW, h, 8, theme::BG2);
    c.drawRect(ox, oy, kMenuW, h, theme::META);
    for (int i = 0; i < n; ++i) {
        const int ry = oy + 8 + i * kMenuRowH;
        if (i == focus) c.fillRoundRect(ox + 6, ry - 2, kMenuW - 12, kMenuRowH, 4, theme::FOCUS);
        putText(c, f12(), fitLine(c, f12(), labels[i], kMenuW - 24), ox + 12, ry + 4, theme::TEXT);
    }
}

std::string fitLine(lgfx::LGFX_Sprite& c, const lgfx::IFont* font, const std::string& s, int maxPx) {
    const std::string t = drawable(s, font, true);
    return pt::utf8::fitWidth(t, maxPx, [&c, font](const char* p, size_t n) { return cpWidth(c, font, p, n); });
}

}} // namespace player::overlay
#endif // ARDUINO
