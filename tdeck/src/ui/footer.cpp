#include "ui/footer.h"
#include "ui/hint_layout.h"
#include "ui/theme.h"
#include <cstring>

namespace ui {

namespace {
constexpr int kKeyLabelGap = 4;   // key to its label
constexpr int kItemGap = 12;      // between items, when they fit
constexpr int kItemGapMin = 6;    // narrowest gap between items; below that the last label is cut
constexpr size_t kCutBytes = 96;  // the longest label that can be cut (labels are short)

// Width of s in the 12 px font, with no heap string. nullptr and "" are 0.
int textW(lgfx::LGFX_Sprite& c, const char* s) {
    return (s && *s) ? c.textWidth(s) : 0;
}

// The start of s that fits in budget px, then "...". Nothing is drawn when not even one
// character fits in front of the ellipsis.
void drawCut(lgfx::LGFX_Sprite& c, const lgfx::IFont* f, int x, int y, const char* s, int budget) {
    char buf[kCutBytes + 4];
    size_t n = std::strlen(s);
    if (n > kCutBytes) n = kCutBytes;
    // Width of the first len bytes, measured in place: no copy on the heap.
    auto widthOf = [&](size_t len) -> int {
        std::memcpy(buf, s, len);
        buf[len] = '\0';
        return c.textWidth(buf);
    };
    const size_t len = hintlayout::fitPrefix(s, n, budget - c.textWidth("..."), widthOf);
    if (len == 0) return;
    std::memcpy(buf, s, len);
    std::memcpy(buf + len, "...", 4);   // the 4 bytes include the terminating '\0'
    c.drawString(buf, x, y, f);
}
} // namespace

void drawKeyHints(lgfx::LGFX_Sprite& c, int y, std::initializer_list<KeyHint> items,
                  int x, int w, uint16_t keyColour, uint16_t labelColour) {
    const lgfx::IFont* f = &fonts::lgfxJapanGothicP_12;
    c.setFont(f);
    c.setTextDatum(textdatum_t::top_left);

    const KeyHint* h = items.begin();
    int n = static_cast<int>(items.size());
    if (n > hintlayout::kMaxItems) n = hintlayout::kMaxItems;
    hintlayout::Item it[hintlayout::kMaxItems];
    for (int i = 0; i < n; ++i) {
        it[i].keyW = textW(c, h[i].key);
        it[i].labelW = textW(c, h[i].label);
    }
    // A cut label needs room for the ellipsis and one character (a kana, the widest case here).
    const hintlayout::Plan p = hintlayout::plan(it, n, w, kKeyLabelGap, kItemGap, kItemGapMin,
                                                 textW(c, "...") + textW(c, "あ"));

    int cx = x;
    for (int i = 0; i < p.count; ++i) {
        const bool last = (i == p.count - 1);
        const bool showLabel = it[i].labelW > 0 && !(last && p.lastLabelW == 0);
        if (it[i].keyW > 0) {
            c.setTextColor(keyColour);
            c.drawString(h[i].key, cx, y, f);
            cx += it[i].keyW;
            if (showLabel) cx += kKeyLabelGap;
        }
        if (showLabel) {
            c.setTextColor(labelColour);
            if (last && p.lastLabelW > 0 && p.lastLabelW < it[i].labelW) {
                drawCut(c, f, cx, y, h[i].label, p.lastLabelW);
            } else {
                c.drawString(h[i].label, cx, y, f);
            }
            cx += it[i].labelW;
        }
        if (!last) cx += p.gap;
    }
}

void drawFooterHint(lgfx::LGFX_Sprite& c, std::initializer_list<KeyHint> items) {
    c.fillRect(0, kFooterRuleY, 320, 240 - kFooterRuleY, theme::BG);
    c.fillRect(0, kFooterRuleY, 320, 1, theme::DIVIDER);
    drawKeyHints(c, kFooterTextY, items, 6, kFooterTextMaxW);
}

void drawFooterHint(lgfx::LGFX_Sprite& c, const char* text) {
    c.fillRect(0, kFooterRuleY, 320, 240 - kFooterRuleY, theme::BG);
    c.fillRect(0, kFooterRuleY, 320, 1, theme::DIVIDER);
    const lgfx::IFont* f = &fonts::lgfxJapanGothicP_12;
    theme::drawText(c, theme::fitText(c, f, std::string(text ? text : ""), kFooterTextMaxW), 6, kFooterTextY, theme::META, f);
}

} // namespace ui
