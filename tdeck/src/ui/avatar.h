#pragma once
#include <LovyanGFX.hpp>
#include <cstdint>
#include <string>

namespace ui {

// A channel avatar: a circle of d x d px with its top-left corner at (x, y).
//   px, pw, ph: the image from net::thumbs, RGB565, requested as d x d with a cover
//               crop, or nullptr while it has not arrived (or cannot be fetched).
//   name:       the channel name. Without an image its first character is drawn on a
//               coloured disc, so loading and failed avatars look intentional.
//   bg:         the colour behind the circle; the corners outside it are painted with bg.
void drawAvatar(lgfx::LGFX_Sprite& c, int x, int y, int d,
                const uint16_t* px, int pw, int ph, const std::string& name, uint16_t bg);

} // namespace ui
