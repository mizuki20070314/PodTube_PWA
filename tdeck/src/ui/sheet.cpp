#include "ui/sheet.h"
#include "ui/theme.h"
#include "core/i18n.h"

namespace ui {

bool Sheet::handleEvent(const InputEvent& ev) {
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_DOWN) {
            if (focus + 1 < (int)items.size()) ++focus;
            return true;
        }
        if (ev.key == InputEvent::K_UP) {
            if (focus > 0) --focus;
            return true;
        }
        if (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER) {
            if (onSelect) onSelect(focus);
            return true;
        }
        if (ev.key == InputEvent::K_BACKSPACE || ev.key == InputEvent::K_ESC) {
            // signal close via -1
            if (onSelect) onSelect(-1);
            return true;
        }
    }
    return false;
}

void Sheet::draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h) {
    if (!visible) return;
    int itemH = 24;
    int sh = (int)items.size() * itemH + 12;
    if (sh > h) sh = h;
    int sy = y + h - sh;
    c.fillRoundRect(x + 8, sy, w - 16, sh, 8, theme::BG2);
    c.drawRect(x + 8, sy, w - 16, sh, theme::META);
    for (size_t i = 0; i < items.size(); ++i) {
        int iy = sy + 6 + (int)i * itemH;
        if ((int)i == focus) c.fillRoundRect(x + 12, iy - 2, w - 24, itemH, 4, theme::FOCUS);
        theme::drawText(c, items[i], x + 16, iy + 4, theme::TEXT, &fonts::lgfxJapanGothicP_12);
    }
}

} // namespace ui
