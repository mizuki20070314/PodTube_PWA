#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Row model and layout arithmetic of ui::MenuList. Pure C++ (no Arduino, no
// LovyanGFX) so the host tests in test/native can check the focus and scroll rules.
namespace ui {

// Icons drawn with primitives by ui::drawIcon (ui/icons.h).
enum class Icon : uint8_t { None, History, Bookmark, Bell, People, Download, Playlist, Gear, Key, Person, Info };

// One row of a MenuList. A header row is a section title: it is not focusable.
struct MenuRow {
    std::string label;
    std::string value;          // right-aligned in META; empty = no value
    Icon icon = Icon::None;
    bool header = false;
    bool chevron = false;       // ">" at the right edge: Enter opens something
    bool changeable = false;    // Left/Right change the value (MenuList::onChange)
    int id = 0;                 // the caller's identifier for the row
};

namespace menu {

constexpr int kRowH = 24;      // item row
constexpr int kHeaderH = 18;   // section header row

int heightOf(const MenuRow& r);
int contentHeight(const std::vector<MenuRow>& rows);
// y of row idx's top, measured from the top of the content (the first row is 0).
int rowTop(const std::vector<MenuRow>& rows, int idx);
int maxScroll(const std::vector<MenuRow>& rows, int viewH);
// Index of the first item (non-header) row, or 0 when there is none.
int firstItem(const std::vector<MenuRow>& rows);
// The next item row after `from` in direction dir (+1 down, -1 up). Returns `from`
// when there is no item row further along.
int nextItem(const std::vector<MenuRow>& rows, int from, int dir);
// `idx` moved onto an item row: forward first, then backward. Returns 0 for an
// empty list and `idx` unchanged when every row is a header.
int clampFocus(const std::vector<MenuRow>& rows, int idx);
// The scroll offset (px) that keeps row `focus` inside a view of viewH px, moving as
// little as possible from `cur`. A header directly above the focused row scrolls into
// view with it.
int scrollFor(const std::vector<MenuRow>& rows, int focus, int cur, int viewH);

} // namespace menu
} // namespace ui
