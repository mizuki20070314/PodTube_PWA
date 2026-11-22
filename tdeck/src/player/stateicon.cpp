#include "player/stateicon.h"
#ifdef ARDUINO

namespace player { namespace stateicon {

namespace {
// The eight positions of the spinner's ring (radius 4 px), clockwise from the right.
const int8_t kDotX[8] = {4, 3, 0, -3, -4, -3, 0, 3};
const int8_t kDotY[8] = {0, 3, 4, 3, 0, -3, -4, -3};
}

void draw(lgfx::LGFX_Sprite& c, Kind kind, int x, int y, uint16_t fg, int spin) {
    switch (kind) {
    case Kind::Play:    // a right-pointing triangle, 9 px high, 8 px wide
        c.fillTriangle(x + 3, y + 2, x + 3, y + 10, x + 11, y + 6, fg);
        break;
    case Kind::Pause:   // two bars, 3 px wide with a 2 px gap
        c.fillRect(x + 3, y + 2, 3, 9, fg);
        c.fillRect(x + 8, y + 2, 3, 9, fg);
        break;
    case Kind::Buffering: {   // the head dot and the two dots behind it are lit; the ring turns
        const int cx = x + 6, cy = y + 6;
        for (int j = 0; j < 3; ++j) {
            const int k = ((spin - j) % 8 + 8) % 8;
            c.fillCircle(cx + kDotX[k], cy + kDotY[k], j == 0 ? 2 : 1, fg);
        }
        break;
    }
    case Kind::Ended: {       // replay: a clockwise arc from the right round to the top, the gap at the
                              // top right, and the arrowhead at the end of the arc (pointing right)
        const int cx = x + 6, cy = y + 6;
        c.fillArc(cx, cy, 5, 3, 0.5f, 270.0f, fg);
        c.fillTriangle(x + 4, y + 0, x + 4, y + 4, x + 9, y + 2, fg);
        break;
    }
    case Kind::Error:   // an exclamation mark
        c.fillRect(x + 5, y + 1, 3, 8, fg);
        c.fillRect(x + 5, y + 10, 3, 3, fg);
        break;
    case Kind::None:
    default:
        break;
    }
}

void drawLarge(lgfx::LGFX_Sprite& c, Kind kind, int cx, int cy, uint16_t disc, uint16_t fg) {
    c.fillCircle(cx, cy, kLargeR, disc);
    switch (kind) {
    case Kind::Play:    // the centroid of the triangle is on the centre line (x = cx)
        c.fillTriangle(cx - 6, cy - 13, cx - 6, cy + 13, cx + 12, cy, fg);
        break;
    case Kind::Pause:   // two bars, symmetric about cx
        c.fillRect(cx - 11, cy - 12, 8, 24, fg);
        c.fillRect(cx + 4, cy - 12, 8, 24, fg);
        break;
    default:
        break;
    }
}

}} // namespace player::stateicon

#endif // ARDUINO
