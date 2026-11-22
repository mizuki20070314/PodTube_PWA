#include "ui/menulist.h"
#include "ui/icons.h"
#include "ui/theme.h"

#include <algorithm>

namespace {

const lgfx::IFont* bodyFont() { return &fonts::lgfxJapanGothicP_12; }

int textPx(lgfx::LGFX_Sprite& c, const lgfx::IFont* f, const std::string& s) {
    c.setFont(f);
    return c.textWidth(s.c_str());
}

// A ">" chevron with 2 px strokes: its left edge is x, its right edge x + 5, centred on cy.
void drawChevron(lgfx::LGFX_Sprite& c, int x, int cy, uint16_t col) {
    c.drawLine(x,     cy - 4, x + 4, cy,     col);
    c.drawLine(x + 4, cy,     x,     cy + 4, col);
    c.drawLine(x + 1, cy - 4, x + 5, cy,     col);
    c.drawLine(x + 5, cy,     x + 1, cy + 4, col);
}

} // namespace

namespace ui {

void MenuList::setRows(std::vector<MenuRow> r) {
    rows = std::move(r);
    setFocus(focus);
}

void MenuList::setFocus(int idx) {
    focus = menu::clampFocus(rows, idx);
    targetY_ = menu::scrollFor(rows, focus, targetY_, viewH_);
}

bool MenuList::handleEvent(const InputEvent& ev) {
    if (ev.type != InputEvent::Key) return false;
    const int n = static_cast<int>(rows.size());
    const bool onItem = focus >= 0 && focus < n && !rows[focus].header;

    if (ev.key == InputEvent::K_DOWN || ev.key == InputEvent::K_UP) {
        const int dir = ev.key == InputEvent::K_DOWN ? 1 : -1;
        const int next = menu::nextItem(rows, focus, dir);
        if (next != focus) setFocus(next);
        return true;
    }
    if (ev.key == InputEvent::K_LEFT || ev.key == InputEvent::K_RIGHT) {
        if (!onItem || !rows[focus].changeable || !onChange) return false;
        onChange(focus, ev.key == InputEvent::K_RIGHT ? 1 : -1);
        return true;
    }
    if (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER) {
        if (onItem && onSelect) onSelect(focus);
        return true;
    }
    return false;
}

bool MenuList::animate() {
    const int d = targetY_ - scrollY_;
    if (d == 0) return false;
    int step = d / 2;                        // ease-out: half of the remaining distance
    if (step == 0) step = d > 0 ? 1 : -1;    // at least 1 px per step, so it always lands
    scrollY_ += step;
    return true;
}

void MenuList::draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h) {
    c.fillRect(x, y, w, h, theme::BG);
    if (w <= 0 || h <= 0) return;
    viewH_ = h;
    focus = menu::clampFocus(rows, focus);
    targetY_ = menu::scrollFor(rows, focus, targetY_, h);
    if (!shown_) {
        scrollY_ = targetY_;
        shown_ = true;
    }
    const int maxS = menu::maxScroll(rows, h);
    scrollY_ = std::min(std::max(scrollY_, 0), maxS);

    c.setClipRect(x, y, w, h);
    int ry = y - scrollY_;
    for (int i = 0; i < static_cast<int>(rows.size()) && ry < y + h; ++i) {
        const int rh = menu::heightOf(rows[i]);
        if (ry + rh > y) drawRow(c, i, x, ry, w, rh);
        ry += rh;
    }
    c.clearClipRect();

    // Scroll position: a 2 px bar on the right edge, outside the focus box.
    if (maxS > 0) {
        const int total = menu::contentHeight(rows);
        int th = static_cast<int>(static_cast<long>(h) * h / total);
        th = std::min(std::max(th, 12), h);
        const int ty = y + static_cast<int>(static_cast<long>(scrollY_) * (h - th) / maxS);
        c.fillRect(x + w - 2, ty, 2, th, theme::META);
    }
}

void MenuList::drawRow(lgfx::LGFX_Sprite& c, int i, int x, int ry, int w, int rh) {
    const MenuRow& r = rows[i];
    const lgfx::IFont* f = bodyFont();
    const int right = x + w - 12;  // right edge of the row's content

    if (r.header) {
        const std::string t = theme::fitText(c, f, r.label, w - 24);
        theme::drawText(c, t, x + 12, ry + 3, theme::META, f);
        const int lineX = x + 12 + textPx(c, f, t) + 6;
        if (lineX < right) c.fillRect(lineX, ry + 9, right - lineX, 1, theme::DIVIDER);
        return;
    }

    const bool focused = (i == focus);
    const uint16_t rowBg = focused ? theme::FOCUS : theme::BG;
    if (focused) {
        c.fillRect(x + 2, ry + 2, w - 4, rh - 4, theme::FOCUS);
        c.fillRect(x + 2, ry + 2, 2, rh - 4, theme::ACCENT);
    }
    const int textY = ry + (rh - 12) / 2;

    int labelX = x + 12;
    if (r.icon != Icon::None) {
        drawIcon(c, r.icon, x + 10, ry + (rh - 16) / 2, focused ? theme::TEXT : theme::META, rowBg);
        labelX = x + 32;
    }

    int valueRight = right;
    if (r.chevron) {
        drawChevron(c, right - 5, ry + rh / 2, theme::META);
        valueRight = right - 14;
    }
    int labelRight = valueRight - 8;  // keeps the label clear of the value
    if (!r.value.empty()) {
        const std::string v = theme::fitText(c, f, r.value, 120);
        const int vw = textPx(c, f, v);
        theme::drawText(c, v, valueRight - vw, textY, theme::META, f);
        labelRight = valueRight - vw - 8;
    }
    if (labelRight > labelX) {
        theme::drawText(c, theme::fitText(c, f, r.label, labelRight - labelX), labelX, textY,
                        theme::TEXT, f);
    }
}

} // namespace ui
