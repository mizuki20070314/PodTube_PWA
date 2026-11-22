#pragma once
// Layout of one row of key hints ("KEY label  KEY label ..."). Free of LovyanGFX, so the
// decisions can be checked on the host (test/native/hint_layout_test.cpp). ui/footer.cpp
// measures each key and label with the font, asks plan() where each one goes, then draws.
#include <cstddef>
#include "core/utf8.h"

namespace ui { namespace hintlayout {

constexpr int kMaxItems = 8;

// Widths in px. 0 = absent (no key, or no label).
struct Item {
    int keyW = 0;
    int labelW = 0;
};

struct Plan {
    int gap = 0;          // px between two drawn items
    int count = 0;        // items drawn from the front; the rest do not fit
    // Label budget of the last drawn item: -1 = the whole label, 0 = no label (key only),
    // more than 0 = cut the label to this width and end it with "...".
    int lastLabelW = -1;
};

// Places n items in maxW px, in this order:
//  1. gapIdeal between items, when everything fits;
//  2. otherwise the widest gap in [gapMin, gapIdeal) that fits;
//  3. otherwise gapMin, and trailing items are dropped until the last one left has room for
//     its key. That last label is cut to the room left, if the room is at least minCutW (the
//     ellipsis plus one character, so a cut label never shows only "..."); if not, that item is
//     shown with its key only.
// keyLabelGap is the space between a key and its label, and only applies when both are present.
Plan plan(const Item* items, int n, int maxW, int keyLabelGap,
          int gapIdeal, int gapMin, int minCutW);

// Byte length of the longest prefix of s (n bytes) that ends on a code point boundary and
// whose width is at most budget. widthOfPrefix(len) gives the width of the first len bytes,
// and must not decrease as len grows.
template <class WidthOfPrefix>
size_t fitPrefix(const char* s, size_t n, int budget, WidthOfPrefix&& widthOfPrefix) {
    size_t best = 0, i = 0;
    while (i < n) {
        pt::utf8::next(s, n, i);   // advances i past one code point (an invalid byte is one)
        if (widthOfPrefix(i) > budget) break;
        best = i;
    }
    return best;
}

}} // namespace ui::hintlayout
