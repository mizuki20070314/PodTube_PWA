#pragma once
#include <LovyanGFX.hpp>
#include <cstdint>
#include "ui/menu_model.h"

namespace ui {

// Draws `icon` into the 16 x 16 box whose top-left corner is (x, y). fg is the icon
// colour; bg is the colour behind the icon (the notch of the bookmark and the hole of
// the gear are painted with it).
void drawIcon(lgfx::LGFX_Sprite& c, Icon icon, int x, int y, uint16_t fg, uint16_t bg);

} // namespace ui
