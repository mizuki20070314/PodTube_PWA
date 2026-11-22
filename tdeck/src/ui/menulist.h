#pragma once
#include <LovyanGFX.hpp>
#include <functional>
#include <vector>
#include "hal/input.h"
#include "ui/menu_model.h"

namespace ui {

// Settings-style list: item rows with an optional icon, a label, a right-aligned value
// and an optional chevron, plus section header rows. Up/Down move the focus over the
// item rows; the focused row has a FOCUS background and a 2 px red bar on its left.
// The list scrolls in pixels towards the focused row: call animate() from tick() and
// mark the screen dirty while it returns true.
class MenuList {
public:
    std::vector<MenuRow> rows;
    int focus = 0;                           // index of the focused item row
    std::function<void(int)> onSelect;       // Enter / Click on an item: row index
    std::function<void(int, int)> onChange;  // Left / Right on a changeable item: row index, +1 or -1

    void setRows(std::vector<MenuRow> r);    // replaces the rows; the focus is kept (clamped)
    void setFocus(int idx);                  // moves the focus to an item row and scrolls to it
    bool handleEvent(const InputEvent& ev);  // true when the key was used
    // Draws into (x, y, w, h). The footer is not drawn here (see ui::drawFooterHint).
    void draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h);
    // One step of the scroll animation. Returns true when the offset changed.
    bool animate();

private:
    int viewH_ = 0;       // height of the last draw
    int scrollY_ = 0;     // current scroll offset, px
    int targetY_ = 0;     // offset the list moves towards
    bool shown_ = false;  // the first draw jumps to the target instead of animating
    void drawRow(lgfx::LGFX_Sprite& c, int i, int x, int ry, int w, int rh);
};

} // namespace ui
