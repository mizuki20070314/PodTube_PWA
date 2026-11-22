#include "ui/hint_layout.h"

namespace ui { namespace hintlayout {

namespace {
// Key, the gap between key and label (when both exist), and the label.
int itemWidth(const Item& it, int keyLabelGap) {
    if (it.keyW > 0 && it.labelW > 0) return it.keyW + keyLabelGap + it.labelW;
    return it.keyW + it.labelW;
}
} // namespace

Plan plan(const Item* items, int n, int maxW, int keyLabelGap,
          int gapIdeal, int gapMin, int minCutW) {
    Plan p;
    if (!items || n <= 0) return p;
    if (n > kMaxItems) n = kMaxItems;
    if (gapMin > gapIdeal) gapMin = gapIdeal;
    if (gapMin < 0) gapMin = 0;
    p.gap = gapIdeal;

    int total = 0;
    for (int i = 0; i < n; ++i) total += itemWidth(items[i], keyLabelGap);
    const int gaps = n - 1;

    // 1. Everything fits at the ideal gap.
    if (total + gaps * gapIdeal <= maxW) {
        p.count = n;
        return p;
    }
    // 2. Everything fits when the gaps shrink. (gaps > 0: a single item has no gap.)
    if (gaps > 0 && total + gaps * gapMin <= maxW) {
        p.gap = (maxW - total) / gaps;   // gapMin <= gap < gapIdeal here
        p.count = n;
        return p;
    }
    // 3. Narrowest gaps. Take items from the front while the last one has room for its key.
    p.gap = gapMin;
    for (int count = n; count >= 1; --count) {
        int used = 0;   // the first count-1 items, each followed by a gap
        for (int i = 0; i < count - 1; ++i) used += itemWidth(items[i], keyLabelGap) + gapMin;
        const int room = maxW - used;
        const Item& last = items[count - 1];
        if (last.keyW > room) continue;   // not even the key: drop this item and try one less
        const int keyGap = (last.keyW > 0 && last.labelW > 0) ? keyLabelGap : 0;
        const int labelRoom = room - last.keyW - keyGap;
        p.count = count;
        if (last.labelW <= labelRoom) {
            p.lastLabelW = -1;
        } else {
            p.lastLabelW = (labelRoom >= minCutW) ? labelRoom : 0;
        }
        return p;
    }
    p.count = 0;
    return p;
}

}} // namespace ui::hintlayout
