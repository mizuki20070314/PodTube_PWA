#pragma once
#ifdef ARDUINO
#include <LovyanGFX.hpp>
#include <memory>
#include <string>
#include <vector>
#include "player/stateicon.h"

// Renders the player's overlays (OverlayLayer in player/player.h): the caption line and the menu
// panel. Called from the UI task only. The text here does not go through ui::drawableText or
// theme::drawText: their glyph-width cache is UI-thread only, and the video task draws the HUD with
// it while a caption or a menu is being rendered. The helpers below use the font directly.
namespace player { namespace overlay {

// A sprite of the back buffer's pixel format (16 bpp, PSRAM), cleared to black. nullptr on failure.
std::unique_ptr<lgfx::LGFX_Sprite> makeLayer(int w, int h);

// The caption for `text`: up to two lines of 16 px white text on a solid black box, centred and
// bottom-aligned to picture row 207. Returns nullptr when nothing drawable is left. x, y, w, h are
// the layer's place on the LCD.
std::unique_ptr<lgfx::LGFX_Sprite> renderCaption(const std::string& text, int& x, int& y, int& w, int& h);

// The large icon for a moment over the picture (Play or Pause): a keyed layer, a dark disc with the icon
// in white, centred in the picture area. Its corners are 0, so the picture shows through them.
std::unique_ptr<lgfx::LGFX_Sprite> renderFlashIcon(stateicon::Kind kind, int& x, int& y, int& w, int& h);

// The menu panel: kMenuW wide, one 24 px row per label. menuPlacement() centres a panel of `rows`
// rows in the picture area (LCD rows 30..209).
constexpr int kMenuW = 200;
constexpr int kMenuRowH = 24;
int menuHeight(int rows);
void menuPlacement(int rows, int& x, int& y, int& w, int& h);

// Draws the panel with its top-left corner at (ox, oy) into any sprite. The focused row (-1: none)
// gets the FOCUS background. Labels are cut to the panel width.
void drawMenu(lgfx::LGFX_Sprite& c, int ox, int oy, const std::vector<std::string>& labels, int focus);

// `s` cut to maxPx with "..." when it is too wide, and filtered to what the font can draw.
std::string fitLine(lgfx::LGFX_Sprite& c, const lgfx::IFont* font, const std::string& s, int maxPx);

}} // namespace player::overlay
#endif // ARDUINO
