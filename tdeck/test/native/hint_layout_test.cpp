#include "test.h"
#include "ui/hint_layout.h"
#include <string>
#include <vector>

using namespace ui::hintlayout;

namespace {
constexpr int kKeyLabelGap = 4;
constexpr int kGapIdeal = 12;
constexpr int kGapMin = 8;
constexpr int kMinCut = 21;   // room a cut label needs: "..." (9 px) plus one 12 px character
constexpr int kFooterW = 308;

// Width of what plan() asks to draw: the first count items, the last one with its
// label cut to lastLabelW, and the gaps between them.
int drawnWidth(const std::vector<Item>& items, const Plan& p) {
    if (p.count <= 0) return 0;
    int w = 0;
    for (int i = 0; i < p.count; ++i) {
        Item it = items[i];
        if (i == p.count - 1 && p.lastLabelW != -1) {
            it.labelW = (p.lastLabelW == 0) ? 0 : (p.lastLabelW < it.labelW ? p.lastLabelW : it.labelW);
        }
        if (it.keyW > 0 && it.labelW > 0) w += it.keyW + kKeyLabelGap + it.labelW;
        else w += it.keyW + it.labelW;
    }
    return w + (p.count - 1) * p.gap;
}
} // namespace

// The home row in Japanese, 276 px of items: 4 gaps of 8 px just fit (308 px).
TEST(hint_gap_shrinks_to_fit) {
    Item it[] = {{24, 24}, {31, 24}, {7, 48}, {7, 24}, {7, 60}};   // 52 59 59 35 71
    Plan p = plan(it, 5, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 5);
    ASSERT_EQ(p.gap, 8);
    ASSERT_EQ(p.lastLabelW, -1);
}

TEST(hint_fits_at_ideal_gap) {
    Item it[] = {{24, 24}, {31, 24}, {7, 24}, {7, 36}, {26, 24}};   // 52 59 35 47 54 = 247
    Plan p = plan(it, 5, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 5);
    ASSERT_EQ(p.gap, kGapIdeal);
    ASSERT_EQ(p.lastLabelW, -1);
}

TEST(hint_gap_between_min_and_ideal) {
    Item it[] = {{24, 24}, {31, 24}, {7, 48}, {7, 24}, {5, 56}};   // 52 59 59 35 65 = 270
    Plan p = plan(it, 5, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 5);
    ASSERT_EQ(p.gap, 9);   // (308 - 270) / 4
    ASSERT_EQ(p.lastLabelW, -1);
}

TEST(hint_last_label_is_cut_when_gaps_are_at_minimum) {
    Item it[] = {{24, 24}, {31, 24}, {7, 48}, {26, 120}};   // 52 59 59 150 = 320
    Plan p = plan(it, 4, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 4);
    ASSERT_EQ(p.gap, kGapMin);
    ASSERT_EQ(p.lastLabelW, 84);   // 308 - (52+59+59 + 3*8) - 26 - 4
}

TEST(hint_label_dropped_when_only_the_ellipsis_would_fit) {
    Item it[] = {{100, 0}, {100, 0}, {45, 0}, {26, 120}};   // room for the last label: 9 px
    Plan p = plan(it, 4, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 4);
    ASSERT_EQ(p.lastLabelW, 0);   // key only; a cut label would be "..." alone
}

TEST(hint_label_dropped_below_one_character_of_room) {
    Item it[] = {{100, 0}, {100, 0}, {39, 0}, {26, 120}};   // room for the last label: 15 px
    Plan p = plan(it, 4, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 4);
    ASSERT_EQ(p.lastLabelW, 0);
}

TEST(hint_drops_item_whose_key_does_not_fit) {
    Item it[] = {{24, 24}, {31, 24}, {7, 48}, {200, 0}};
    Plan p = plan(it, 4, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 3);
    ASSERT_EQ(p.lastLabelW, -1);   // the third item now has the room for its whole label
}

TEST(hint_single_item_label_cut) {
    Item it[] = {{20, 200}};
    Plan p = plan(it, 1, 60, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 1);
    ASSERT_EQ(p.lastLabelW, 36);   // 60 - 20 - 4
}

TEST(hint_key_only_and_label_only_items) {
    Item it[] = {{26, 0}, {0, 30}};
    Plan p = plan(it, 2, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, 2);
    ASSERT_EQ(p.gap, kGapIdeal);
}

TEST(hint_empty_and_no_room) {
    Item one[] = {{26, 0}};
    ASSERT_EQ(plan(nullptr, 0, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut).count, 0);
    ASSERT_EQ(plan(one, 1, 20, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut).count, 0);
}

TEST(hint_clamps_item_count) {
    Item it[10];
    for (auto& x : it) x = {10, 0};
    Plan p = plan(it, 10, kFooterW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
    ASSERT_EQ(p.count, kMaxItems);
}

// Every combination in a grid: the drawn row never exceeds maxW, the gap stays in range,
// and only the last label is ever cut.
TEST(hint_sweep_never_overflows) {
    const int keys[] = {0, 7, 26, 200};
    const int labels[] = {0, 24, 120, 300};
    const int widths[] = {20, 60, 120, 200, 308};
    // n items, each one a (key, label) pair from the 4 x 4 grid: 16 pairs, counted in base 16.
    for (int n = 1; n <= 4; ++n) {
        int combos = 1;
        for (int i = 0; i < n; ++i) combos *= 16;
        for (int c = 0; c < combos; ++c) {
            std::vector<Item> items;
            int v = c;
            bool empty = false;
            for (int i = 0; i < n; ++i) {
                const int k = keys[(v % 16) / 4], l = labels[(v % 16) % 4];
                v /= 16;
                if (k == 0 && l == 0) empty = true;
                items.push_back({k, l});
            }
            if (empty) continue;
            for (int maxW : widths) {
                Plan p = plan(items.data(), n, maxW, kKeyLabelGap, kGapIdeal, kGapMin, kMinCut);
                ASSERT_TRUE(p.count >= 0 && p.count <= n);
                if (p.count > 1) {
                    ASSERT_TRUE(p.gap >= kGapMin && p.gap <= kGapIdeal);
                }
                ASSERT_TRUE(drawnWidth(items, p) <= maxW);
                // A cut label is only used when it is shorter than the whole label, and only
                // on the last drawn item.
                if (p.lastLabelW > 0) {
                    ASSERT_TRUE(p.count >= 1);
                    ASSERT_TRUE(p.lastLabelW < items[p.count - 1].labelW);
                }
                if (p.lastLabelW == -1 && p.count == n && p.count > 1) {
                    // Everything shown in full: the total must fit with the gap used.
                    int full = 0;
                    for (auto& it : items) {
                        full += (it.keyW > 0 && it.labelW > 0) ? it.keyW + kKeyLabelGap + it.labelW
                                                               : it.keyW + it.labelW;
                    }
                    ASSERT_TRUE(full + (n - 1) * p.gap <= maxW);
                }
            }
        }
    }
}

TEST(fit_prefix_ascii) {
    const std::string s = "abcdef";
    auto w = [](size_t len) { return static_cast<int>(6 * len); };
    ASSERT_EQ(fitPrefix(s.data(), s.size(), 20, w), 3u);
    ASSERT_EQ(fitPrefix(s.data(), s.size(), 5, w), 0u);
    ASSERT_EQ(fitPrefix(s.data(), s.size(), 36, w), 6u);
    ASSERT_EQ(fitPrefix(s.data(), s.size(), 0, w), 0u);
}

TEST(fit_prefix_stops_on_code_point_boundary) {
    // Three kanji (3 bytes, 12 px each).
    const std::string s = "\xE9\x81\xB8\xE6\x8A\x9E\xE8\x82\xA2";   // 選択肢
    auto w = [&s](size_t len) {
        return static_cast<int>(12 * pt::utf8::length(s.substr(0, len)));
    };
    ASSERT_EQ(fitPrefix(s.data(), s.size(), 30, w), 6u);   // two kanji; never a cut inside one
    ASSERT_EQ(fitPrefix(s.data(), s.size(), 11, w), 0u);
    ASSERT_EQ(fitPrefix(s.data(), s.size(), 36, w), 9u);
}
