#include "ui/menu_model.h"

#include <algorithm>

namespace ui { namespace menu {

int heightOf(const MenuRow& r) { return r.header ? kHeaderH : kRowH; }

int contentHeight(const std::vector<MenuRow>& rows) {
    int h = 0;
    for (const auto& r : rows) h += heightOf(r);
    return h;
}

int rowTop(const std::vector<MenuRow>& rows, int idx) {
    int y = 0;
    const int n = std::min<int>(idx, static_cast<int>(rows.size()));
    for (int i = 0; i < n; ++i) y += heightOf(rows[i]);
    return y;
}

int maxScroll(const std::vector<MenuRow>& rows, int viewH) {
    return std::max(0, contentHeight(rows) - viewH);
}

int firstItem(const std::vector<MenuRow>& rows) {
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        if (!rows[i].header) return i;
    }
    return 0;
}

int nextItem(const std::vector<MenuRow>& rows, int from, int dir) {
    const int n = static_cast<int>(rows.size());
    const int step = dir < 0 ? -1 : 1;
    for (int j = from + step; j >= 0 && j < n; j += step) {
        if (!rows[j].header) return j;
    }
    return from;
}

int clampFocus(const std::vector<MenuRow>& rows, int idx) {
    const int n = static_cast<int>(rows.size());
    if (n == 0) return 0;
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    if (!rows[idx].header) return idx;
    for (int j = idx; j < n; ++j) {
        if (!rows[j].header) return j;
    }
    for (int j = idx - 1; j >= 0; --j) {
        if (!rows[j].header) return j;
    }
    return idx;
}

int scrollFor(const std::vector<MenuRow>& rows, int focus, int cur, int viewH) {
    const int maxS = maxScroll(rows, viewH);
    int s = std::min(std::max(cur, 0), maxS);
    const int n = static_cast<int>(rows.size());
    if (focus < 0 || focus >= n || viewH <= 0) return s;

    int top = rowTop(rows, focus);
    const int bottom = top + heightOf(rows[focus]);
    if (focus > 0 && rows[focus - 1].header) top = rowTop(rows, focus - 1);

    if (top < s) s = top;
    if (bottom > s + viewH) s = bottom - viewH;
    return std::min(std::max(s, 0), maxS);
}

}} // namespace ui::menu
