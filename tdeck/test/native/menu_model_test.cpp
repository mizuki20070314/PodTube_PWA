#include "test.h"
#include "ui/menu_model.h"

namespace {
// [0] header, [1] item, [2] item, [3] header, [4] item: heights 18 24 24 18 24 = 108.
std::vector<ui::MenuRow> sampleRows() {
  std::vector<ui::MenuRow> rows(5);
  rows[0].header = true; rows[0].label = "A";
  rows[1].label = "x";
  rows[2].label = "y";
  rows[3].header = true; rows[3].label = "B";
  rows[4].label = "z";
  return rows;
}
} // namespace

TEST(menu_layout) {
  const auto r = sampleRows();
  ASSERT_EQ(ui::menu::heightOf(r[0]), 18);
  ASSERT_EQ(ui::menu::heightOf(r[1]), 24);
  ASSERT_EQ(ui::menu::rowTop(r, 0), 0);
  ASSERT_EQ(ui::menu::rowTop(r, 1), 18);
  ASSERT_EQ(ui::menu::rowTop(r, 3), 66);
  ASSERT_EQ(ui::menu::rowTop(r, 4), 84);
  ASSERT_EQ(ui::menu::contentHeight(r), 108);
  ASSERT_EQ(ui::menu::maxScroll(r, 50), 58);
  ASSERT_EQ(ui::menu::maxScroll(r, 200), 0);
}

TEST(menu_focus_skips_headers) {
  const auto r = sampleRows();
  ASSERT_EQ(ui::menu::firstItem(r), 1);
  ASSERT_EQ(ui::menu::nextItem(r, 2, +1), 4);    // header 3 is skipped
  ASSERT_EQ(ui::menu::nextItem(r, 4, +1), 4);    // nothing further: stays
  ASSERT_EQ(ui::menu::nextItem(r, 4, -1), 2);    // header 3 is skipped going up
  ASSERT_EQ(ui::menu::nextItem(r, 1, -1), 1);    // only a header above: stays
  ASSERT_EQ(ui::menu::clampFocus(r, 0), 1);      // header -> first item
  ASSERT_EQ(ui::menu::clampFocus(r, 3), 4);      // header -> next item (forward first)
  ASSERT_EQ(ui::menu::clampFocus(r, 99), 4);
  ASSERT_EQ(ui::menu::clampFocus(r, -4), 1);
}

TEST(menu_clamp_all_headers_and_empty) {
  std::vector<ui::MenuRow> headers(2);
  headers[0].header = true;
  headers[1].header = true;
  ASSERT_EQ(ui::menu::clampFocus(headers, 1), 1);   // no item at all: unchanged
  ASSERT_EQ(ui::menu::clampFocus({}, 3), 0);
  ASSERT_EQ(ui::menu::firstItem(headers), 0);
}

TEST(menu_scroll_keeps_focus_visible) {
  const auto r = sampleRows();
  // Row 4 (84..108) in a 50 px view: scroll to its bottom edge.
  ASSERT_EQ(ui::menu::scrollFor(r, 4, 0, 50), 58);
  // Row 1 (18..42) from scroll 58: the header above it comes into view, so 0.
  ASSERT_EQ(ui::menu::scrollFor(r, 1, 58, 50), 0);
  // Row 2 (42..66) from 0 in a 50 px view: scroll so the bottom (66) is the view bottom.
  ASSERT_EQ(ui::menu::scrollFor(r, 2, 0, 50), 16);
  // The whole list fits: no scrolling at all.
  ASSERT_EQ(ui::menu::scrollFor(r, 4, 30, 200), 0);
  // Out-of-range focus leaves the offset alone (clamped into range).
  ASSERT_EQ(ui::menu::scrollFor(r, -1, 999, 50), 58);
}

TEST(menu_scroll_brings_header_along) {
  const auto r = sampleRows();
  // Row 4 follows header 3 (66..84): the header is part of the target, so with a
  // 42 px view the offset is 66, which puts the header at the top of the view.
  ASSERT_EQ(ui::menu::scrollFor(r, 4, 0, 42), 66);
}

TEST(menu_focus_visible_in_footer_height_view) {
  // Screens draw their lists above the footer rule: y 40..222 is a 183 px view.
  constexpr int kView = 183;
  std::vector<ui::MenuRow> rows;
  for (int i = 0; i < 15; ++i) {
    ui::MenuRow r;
    r.label = "row";
    r.header = (i % 5 == 0);
    rows.push_back(r);
  }
  ASSERT_TRUE(ui::menu::contentHeight(rows) > kView);   // the list really scrolls
  int s = 0;
  for (int f = 0; f < static_cast<int>(rows.size()); ++f) {
    if (rows[f].header) continue;
    s = ui::menu::scrollFor(rows, f, s, kView);
    const int top = ui::menu::rowTop(rows, f);
    const int bottom = top + ui::menu::heightOf(rows[f]);
    ASSERT_TRUE(top >= s);                 // the focused row starts inside the view ...
    ASSERT_TRUE(bottom <= s + kView);      // ... and ends inside it
    ASSERT_TRUE(s >= 0 && s <= ui::menu::maxScroll(rows, kView));
  }
  // The last row can be reached from the top.
  ASSERT_EQ(ui::menu::scrollFor(rows, static_cast<int>(rows.size()) - 1, 0, kView),
            ui::menu::maxScroll(rows, kView));
}
