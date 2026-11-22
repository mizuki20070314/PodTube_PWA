#include "ui/icons.h"

namespace ui {

void drawIcon(lgfx::LGFX_Sprite& c, Icon icon, int x, int y, uint16_t fg, uint16_t bg) {
    switch (icon) {
    case Icon::History:  // clock: double ring with hour and minute hands
        c.drawCircle(x + 8, y + 8, 7, fg);
        c.drawCircle(x + 8, y + 8, 6, fg);
        c.fillRect(x + 7, y + 4, 2, 5, fg);
        c.fillRect(x + 7, y + 7, 4, 2, fg);
        break;
    case Icon::Bookmark:  // ribbon with a notch cut from its bottom edge
        c.fillRect(x + 4, y + 2, 8, 12, fg);
        c.fillTriangle(x + 4, y + 14, x + 8, y + 10, x + 12, y + 14, bg);
        break;
    case Icon::Bell:
        c.fillCircle(x + 8, y + 5, 4, fg);
        c.fillRect(x + 4, y + 5, 9, 6, fg);
        c.fillRect(x + 2, y + 11, 13, 2, fg);
        c.fillCircle(x + 8, y + 13, 2, fg);
        break;
    case Icon::People:  // two figures; the front one is separated from the back one by a bg halo
        c.fillCircle(x + 5, y + 4, 3, fg);
        c.fillRoundRect(x, y + 8, 9, 8, 3, fg);
        c.fillCircle(x + 11, y + 6, 4, bg);
        c.fillRoundRect(x + 6, y + 9, 10, 7, 4, bg);
        c.fillCircle(x + 11, y + 6, 3, fg);
        c.fillRoundRect(x + 7, y + 10, 9, 5, 3, fg);
        break;
    case Icon::Download:  // arrow pointing into a tray
        c.fillRect(x + 7, y + 1, 2, 9, fg);
        c.fillTriangle(x + 3, y + 8, x + 13, y + 8, x + 8, y + 13, fg);
        c.fillRect(x + 2, y + 14, 12, 2, fg);
        break;
    case Icon::Playlist:  // three lines and a play marker
        c.fillRect(x + 1, y + 2, 10, 2, fg);
        c.fillRect(x + 1, y + 7, 10, 2, fg);
        c.fillRect(x + 1, y + 12, 6, 2, fg);
        c.fillTriangle(x + 11, y + 9, x + 11, y + 15, x + 15, y + 12, fg);
        break;
    case Icon::Gear:  // disc with four teeth and a hole
        c.fillCircle(x + 8, y + 8, 5, fg);
        c.fillRect(x + 7, y + 1, 2, 3, fg);
        c.fillRect(x + 7, y + 12, 2, 3, fg);
        c.fillRect(x + 1, y + 7, 3, 2, fg);
        c.fillRect(x + 12, y + 7, 3, 2, fg);
        c.fillCircle(x + 8, y + 8, 2, bg);
        break;
    case Icon::Key:
        c.drawCircle(x + 5, y + 8, 4, fg);
        c.drawCircle(x + 5, y + 8, 3, fg);
        c.fillRect(x + 9, y + 7, 6, 2, fg);
        c.fillRect(x + 12, y + 9, 2, 3, fg);
        c.fillRect(x + 14, y + 9, 1, 2, fg);
        break;
    case Icon::Person:  // head and shoulders
        c.fillCircle(x + 8, y + 5, 3, fg);
        c.fillRoundRect(x + 3, y + 9, 10, 7, 4, fg);
        break;
    case Icon::Info:  // a circled "i"
        c.drawCircle(x + 8, y + 8, 7, fg);
        c.drawCircle(x + 8, y + 8, 6, fg);
        c.fillRect(x + 7, y + 4, 2, 2, fg);
        c.fillRect(x + 7, y + 7, 2, 5, fg);
        break;
    case Icon::None:
    default:
        break;
    }
}

} // namespace ui
